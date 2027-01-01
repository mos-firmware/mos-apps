#!/usr/bin/env python3
"""Build an offline Wikipedia pack (.moswiki) for the mOS Wikipedia app.

The pack is a single read-only file placed on the SD card at:

    /wikipedia/<anything>.moswiki          (card root, e.g. /wikipedia/en.moswiki)

The mOS Wikipedia app discovers valid packs there and uses them offline with
no network at all: title search, full-text search and article reading.

Sources:
  folder  a directory of .txt/.md articles (title = file name or first "# " line)
  api     fetch a list of titles and/or search queries from Wikipedia (PC needs
          access to *.wikipedia.org)
  zim     convert a Kiwix .zim archive (needs `pip install libzim`)
  relink  add inline links to an existing pack (v1 -> v2), in parallel

Examples:
  python3 make_offline_pack.py folder --lang en --name "My Wiki" \\
      --out en.moswiki articles/
  python3 make_offline_pack.py api --lang en --name "Selected" \\
      --titles titles.txt --out en.moswiki
  python3 make_offline_pack.py zim --lang en --name "Simple English" \\
      --out en.moswiki wikipedia_en_simple_all_nopic.zim
  python3 make_offline_pack.py relink --jobs 12 --out en-v2.moswiki en.moswiki

Pack format v1/v2 (little-endian, all offsets absolute in the file):
  header (128 bytes):
    0  8  magic "MOSWIKI1"
    8  4  version = 1 (or 2 with per-article links)
    12 4  header_size = 128
    16 4  lang_len
    20 4  name_len
    24 4  article_count
    28 4  lemma_count
    32 8  meta_off
    40 8  titles_off
    48 8  title_idx_off
    56 8  lemmas_off
    64 8  lemma_idx_off
    72 8  hash_idx_off
    80 8  postings_off
    88 8  file_size
    96 8  link_idx_off   (v2 only; 0 in v1)
    104 8 links_off      (v2 only; 0 in v1)
  meta: lang bytes then name bytes
  bodies: plain text articles (UTF-8, == Heading == lines), concatenated
  title_idx: u32[article_count], offsets relative to titles_off
  titles: records [u16 title_len, u16 desc_len, u32 body_len, u64 body_off,
          u32 flags, u32 reserved, title bytes, desc bytes]; sorted by
          ASCII-lowercased title bytes; index i is article id i
  lemma_idx: u32[lemma_count], offsets relative to lemmas_off
  lemmas: records [u16 lemma_len, u16 reserved, u32 df, u64 post_off,
          u32 post_len, u32 reserved, lemma bytes]; sorted by lemma bytes
  hash_idx: {u32 fnv1a, u32 lemma_id}[lemma_count], sorted by hash then lemma
  postings: per lemma sorted article ids as varint(id - prev, prev=0) then
            varint(meta); meta bit 7 = lemma occurs in the title,
            low 7 bits = min(term frequency, 127)
  link_idx (v2): u32[article_count], offsets relative to links_off
  links (v2): per-article record [u16 count, u16 reserved,
          count * (u32 body_start, u32 body_len, u32 target_article_id)].
          Links are matched from article titles that appear in the body
          (first occurrence per target, up to 64 per article; whole words,
          ASCII case-insensitive, 1-5 words / 60 bytes; titles shorter than 4
          bytes and single stopwords are skipped; a single-word match must
          start uppercase or non-ASCII). `relink` adds these sections to an
          existing pack without re-reading its source.

Keep the tokenizer and varint rules in sync with apps/wikipedia/wiki_offline.c.
"""
import argparse
import html
import json
import multiprocessing
import os
import re
import shutil
import struct
import sys
import time
import urllib.parse
import urllib.request
from html.parser import HTMLParser

VERSION = 2
HEADER_SIZE = 128
MAGIC = b"MOSWIKI1"
MAX_TITLE = 255
MAX_DESC = 199
MAX_BODY = 120000
MAX_TOKEN = 32
MIN_TOKEN = 3
MAX_QUERY_TERMS = 4
MAX_LINKS = 64
LINK_PHRASE_WORDS = 5
LINK_PHRASE_BYTES = 60
LANGS = ("en", "de", "fr", "es", "it", "ja", "zh")
UA = "MosOfflinePack/0.1 (https://github.com/mos-firmware/mos-apps)"

# Common English function words are not indexed: a search uses the rarer words
# instead, and a title search still works. Missing terms are ignored by the app.
STOPWORDS = frozenset(
    """
    the and for are but not you all any can had her was one our out day get has him his how man
    new now old see two who did its let put say she too use with that this from they have will
    were what when where which while whose your yours their theirs there these those then than
    into over under again further once here both each few more most other some such only own same
    so very just also about after before between through during above below off on' of to in is
    as at by or an be it if no do up my me he we us am was were been being have has had having
    does did doing would should could might must shall may can will would' aren't can't couldn't
    didn't doesn't don't hadn't hasn't haven't isn't shouldn't wasn't weren't won't wouldn't' i'm
    you're he's she's it's we're they're i've you've we've they've i'd you'd he'd she'd we'd
    they'd i'll you'll he'll she'll we'll they'll that's there's what's who's
    """.split()
)

BLOCK_TAGS = {
    "p", "div", "section", "article", "main", "aside", "header", "footer", "nav",
    "ul", "ol", "li", "dl", "dt", "dd", "blockquote", "pre", "br", "hr", "center",
    "figure", "figcaption", "h1", "h2", "h3", "h4", "h5", "h6",
}
SKIP_TAGS = {"script", "style", "table", "figure", "nav", "aside", "footer", "header"}
HEAD_TAGS = {"h2": 2, "h3": 2, "h4": 2, "h5": 2, "h6": 2}


# --------------------------------------------------------------- tokenizer

def norm_key(title):
    """ASCII-only lowercase bytes; must match Normalize() in wiki_offline.c."""
    b = title.encode("utf-8")
    return bytes((x + 32 if 65 <= x <= 90 else x) for x in b)


def _clean_token(tok):
    if len(tok) < MIN_TOKEN or len(tok) > MAX_TOKEN:
        return False
    if all(48 <= b <= 57 for b in tok):
        return False
    return tok not in STOPWORDS


def tokens_from_bytes(data):
    """Yield lowercase tokens; must match Tokenize() in wiki_offline.c."""
    tok = bytearray()
    for x in data:
        if 65 <= x <= 90:
            x += 32
        if (48 <= x <= 57) or (97 <= x <= 122) or x >= 128:
            tok.append(x)
            if len(tok) >= MAX_TOKEN:
                t = bytes(tok)
                tok.clear()
                if _clean_token(t):
                    yield t
        else:
            if tok:
                t = bytes(tok)
                tok.clear()
                if _clean_token(t):
                    yield t
    if tok:
        t = bytes(tok)
        if _clean_token(t):
            yield t


def varint(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def fnv1a32(data):
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


# ------------------------------------------------------------------- links

def _is_word(x):
    return (48 <= x <= 57) or (65 <= x <= 90) or (97 <= x <= 122) or x >= 128


def _lower_bytes(data):
    return bytes((b + 32 if 65 <= b <= 90 else b) for b in data)


def link_targets_from_titles(norm_titles):
    """Drop very short and single stopword titles from link targets."""
    out = {}
    for k, i in norm_titles.items():
        if len(k) < 4:
            continue
        if b" " not in k and k.decode("utf-8", "ignore") in STOPWORDS:
            continue
        out[k] = i
    return out


def compute_links(body, own_id, norm_titles, first_words, max_links=MAX_LINKS):
    """Find article-title phrases in `body` (bytes) for inline link spans.

    Matches whole words, ASCII case-insensitively, up to 5 words / 60 bytes;
    only the first occurrence of each target title is linked. The matched text
    must start with an uppercase letter (or non-ASCII) unless the title is
    multi-word, which keeps common lowercase words from turning into links.
    Returns a list of (byte_start, byte_len, target_article_id) tuples."""
    out = []
    if not body or not norm_titles or max_links <= 0:
        return out
    used = set()
    n = len(body)
    i = 0
    while i < n and len(out) < max_links:
        if not _is_word(body[i]) or (i > 0 and _is_word(body[i - 1])):
            i += 1
            continue
        phrase = b""
        j = i
        words = 0
        word_start = i
        best = None
        while j < n and words < LINK_PHRASE_WORDS:
            while j < n and _is_word(body[j]):
                j += 1
            words += 1
            cand_len = j - i
            if cand_len > LINK_PHRASE_BYTES:
                break
            word = body[(i if words == 1 else word_start):j].lower()
            phrase = word if words == 1 else (phrase + b" " + word)
            if words == 1 and word not in first_words:
                # No title starts with this word; skip the whole word.
                break
            tid = norm_titles.get(phrase)
            if tid is not None and tid != own_id and tid not in used:
                c = body[i]
                if (65 <= c <= 90) or c >= 128 or b" " in phrase:
                    best = (cand_len, tid)
            k = j
            while k < n and body[k] in (32, 9):
                k += 1
            if k >= n or k == j or not _is_word(body[k]):
                break
            word_start = k
            j = k
        if best is not None:
            out.append((i, best[0], best[1]))
            used.add(best[1])
            i += best[0]
        else:
            i += 1
    return out


# ------------------------------------------------------------ text cleanup

def clean_text(text):
    text = text.replace("\r\n", "\n").replace("\r", "\n").replace("\x00", "")
    text = text.replace("\t", " ")
    # Soft-wrapped plain text and HTML both turn into one long line per
    # paragraph; headings and list items keep their own lines.
    raw_lines = [re.sub(r"[ \t]+", " ", line).strip() for line in text.split("\n")]
    out = []
    para = []

    def flush():
        if para:
            out.append(" ".join(x for x in para if x))
            para.clear()

    for line in raw_lines:
        if not line:
            flush()
            if out and out[-1] != "":
                out.append("")
        elif line.startswith(("=", "- ", "* ", "#")):
            flush()
            out.append(line)
        else:
            para.append(line)
    flush()
    while out and out[-1] == "":
        out.pop()
    return "\n".join(out).strip("\n")


def trunc_utf8(data, limit):
    if len(data) <= limit:
        return data, False
    cut = limit
    while cut > 0 and (data[cut] & 0xC0) == 0x80:
        cut -= 1
    return data[:cut], True


def make_desc(body):
    """One-line lead used for search result second lines and article metadata."""
    for line in body.split("\n"):
        s = line.strip()
        if not s or s.startswith("="):
            continue
        s = re.sub(r"\s+", " ", s)
        # Prefer a sentence boundary when one is near the start.
        m = re.search(r"[.!?](?:\s|$)", s[:170])
        if m and m.start() >= 40:
            s = s[: m.end()].strip()
        b = s.encode("utf-8")
        if len(b) > MAX_DESC:
            b, _ = trunc_utf8(b, MAX_DESC - 3)
            b = b + b"..."
        return b.decode("utf-8", "ignore")
    return ""


# ------------------------------------------------------------ HTML -> text

VOID_TAGS = {
    "area", "base", "br", "col", "embed", "hr", "img", "input", "link",
    "meta", "param", "source", "track", "wbr",
}


class _TextExtractor(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.parts = []
        self.skip_stack = []
        self.heading = None
        self.head_buf = []

    @property
    def skip(self):
        return bool(self.skip_stack)

    def _newline(self, n=1):
        self.parts.append("\n" * n)

    def _flush_heading(self):
        if self.heading is not None:
            text = re.sub(r"\s+", " ", "".join(self.head_buf)).strip()
            self.head_buf = []
            self.heading = None
            if text:
                self.parts.append("\n\n== " + text + " ==\n\n")

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if self.skip:
            if tag not in VOID_TAGS:
                self.skip_stack.append(tag)
            return
        if tag in SKIP_TAGS:
            if tag not in VOID_TAGS:
                self.skip_stack.append(tag)
            return
        if tag == "sup":
            cls = (attrs.get("class") or "").lower()
            if "reference" in cls or "noprint" in cls:
                self.skip_stack.append(tag)
                return
        if tag in HEAD_TAGS:
            self._flush_heading()
            self.heading = tag
            self.head_buf = []
            self._newline(2)
            return
        if tag == "li":
            self._newline(1)
            self.parts.append("- ")
            return
        if tag == "tr":
            self._newline(1)
            return
        if tag in BLOCK_TAGS:
            self._newline(2 if tag in ("p", "div", "section", "blockquote", "pre") else 1)

    def handle_startendtag(self, tag, attrs):
        if self.skip:
            return
        if tag in ("br", "hr", "img"):
            self.handle_starttag(tag, attrs)

    def handle_endtag(self, tag):
        if self.skip_stack:
            if tag in self.skip_stack:
                while self.skip_stack:
                    top = self.skip_stack.pop()
                    if top == tag:
                        break
            return
        if tag in HEAD_TAGS and self.heading == tag:
            self._flush_heading()
            return
        if tag in BLOCK_TAGS:
            self._newline(2 if tag in ("p", "div", "section", "blockquote", "pre") else 1)

    def handle_data(self, data):
        if self.skip:
            return
        if self.heading is not None:
            self.head_buf.append(data)
            return
        self.parts.append(data)

    def text(self):
        self._flush_heading()
        raw = "".join(self.parts)
        raw = raw.replace("\xa0", " ")
        # Drop citation markers like [1], [12].
        raw = re.sub(r"\[\d+\]", "", raw)
        # Remove leading whitespace on lines and collapse spaces.
        lines = []
        for line in raw.split("\n"):
            line = re.sub(r"[ \t]+", " ", line).strip()
            lines.append(line)
        raw = "\n".join(lines)
        raw = re.sub(r"\n{3,}", "\n\n", raw)
        return raw.strip()


def html_to_text(markup):
    p = _TextExtractor()
    try:
        p.feed(markup)
        p.close()
    except Exception:
        # Fall back to a crude tag strip if the page is badly malformed.
        return html.unescape(re.sub(r"<[^>]+>", " ", markup))
    return p.text()


# ------------------------------------------------------------ source: folder

def source_folder(root):
    out = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        for name in sorted(filenames):
            ext = os.path.splitext(name)[1].lower()
            if ext not in (".txt", ".md", ".text"):
                continue
            path = os.path.join(dirpath, name)
            with open(path, "rb") as f:
                raw = f.read()
            text = raw.decode("utf-8", "replace")
            title = os.path.splitext(name)[0].strip()
            if ext == ".md":
                lines = text.splitlines()
                for i, line in enumerate(lines):
                    if line.strip() == "":
                        continue
                    if line.startswith("# "):
                        title = line[2:].strip() or title
                        text = "\n".join(lines[:i] + lines[i + 1 :])
                    break
            out.append({"title": title, "body": text, "desc": ""})
    return out


# --------------------------------------------------------------- source: api

def _api_get(lang, params):
    params = dict(params)
    params.setdefault("format", "json")
    params.setdefault("utf8", "1")
    url = "https://%s.wikipedia.org/w/api.php?%s" % (lang, urllib.parse.urlencode(params))
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.loads(resp.read().decode("utf-8", "replace"))


def _read_lines(path):
    out = []
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                out.append(line)
    return out


def source_api(lang, title_files, query_files, titles_extra):
    titles = list(titles_extra or [])
    for path in title_files or []:
        titles.extend(_read_lines(path))
    queries = []
    for path in query_files or []:
        queries.extend(_read_lines(path))

    seen = set()
    ordered = []

    def add_title(t):
        t = t.strip()
        if t and t not in seen:
            seen.add(t)
            ordered.append(t)

    for t in titles:
        add_title(t)

    for q in queries:
        data = _api_get(lang, {
            "action": "query", "list": "search", "srsearch": q, "srlimit": "10",
        })
        for hit in (data.get("query") or {}).get("search") or []:
            add_title(hit.get("title", ""))
        time.sleep(0.5)

    out = []
    for i in range(0, len(ordered), 20):
        batch = ordered[i : i + 20]
        data = _api_get(lang, {
            "action": "query", "prop": "extracts", "explaintext": "1",
            "redirects": "1", "exlimit": "max", "titles": "|".join(batch),
        })
        pages = ((data.get("query") or {}).get("pages") or {})
        got = {}
        for page in pages.values():
            title = (page.get("title") or "").strip()
            extract = page.get("extract")
            if not title or page.get("missing") is not None or not extract:
                continue
            got[title] = extract
            out.append({"title": title, "body": extract, "desc": ""})
        if not got:
            print("  batch returned no articles: %s" % (batch[0],), file=sys.stderr)
        print("  fetched %d/%d titles" % (len(out), len(ordered)), file=sys.stderr)
        time.sleep(0.5)
    return out


# --------------------------------------------------------------- source: zim

ARTICLE_NS_SKIP = (
    "Wikipedia:", "Template:", "Category:", "File:", "Help:", "Portal:",
    "Module:", "Draft:", "MediaWiki:", "Special:", "User:", "Talk:",
)


def source_zim(path, limit):
    try:
        from libzim.reader import Archive
    except ImportError:
        raise SystemExit("zim mode needs python-libzim: pip install libzim")
    arch = Archive(path)
    out = []
    scanned = 0
    # iter_efficient walks clusters in order (about 4x faster than iterating
    # the Archive directly); the pack writer sorts by title anyway.
    for entry in arch.iter_efficient():
        scanned += 1
        try:
            if entry.is_redirect:
                continue
            title = (entry.title or "").strip()
            if not title or title.startswith(ARTICLE_NS_SKIP):
                continue
            item = entry.get_item()
            mime = (item.mimetype or "").lower()
            if not mime.startswith("text/"):
                continue
            raw = bytes(item.content)
            if mime.startswith("text/html"):
                body = html_to_text(raw.decode("utf-8", "replace"))
            else:
                body = raw.decode("utf-8", "replace")
            if body.strip():
                out.append({"title": title, "body": body, "desc": ""})
        except Exception:
            continue
        if scanned % 1000 == 0:
            print("  scanned %d entries, kept %d" % (scanned, len(out)), file=sys.stderr)
        if limit and len(out) >= limit:
            break
    return out


# ------------------------------------------------------------- pack writer

def build_pack(out_path, lang, name, raw_articles, pack_version=VERSION):
    if lang not in LANGS:
        raise SystemExit("unsupported --lang %r; use one of: %s" % (lang, ", ".join(LANGS)))
    lang_b = lang.encode("ascii")
    name_b = name.encode("utf-8")
    if not (1 <= len(lang_b) <= 7):
        raise SystemExit("language code too long")
    if not (1 <= len(name_b) <= 63):
        raise SystemExit("pack name must be 1..63 bytes")

    # Normalize, dedupe and sort by ASCII-lowercased title bytes.
    items = []
    seen = set()
    for a in raw_articles:
        title = (a.get("title") or "").strip()
        if not title or "\n" in title or "\r" in title or "\x00" in title:
            continue
        tb = title.encode("utf-8")
        if len(tb) > MAX_TITLE:
            print("  skip long title (%d bytes): %s" % (len(tb), title[:40]), file=sys.stderr)
            continue
        key = norm_key(title)
        if key in seen:
            continue
        seen.add(key)
        body = clean_text(a.get("body") or "")
        # Pages and text files often start with the title as their first
        # paragraph; the reader already shows it as the heading.
        if body:
            first, _sep, rest = body.partition("\n\n")
            if first.strip().casefold() == title.casefold():
                body = clean_text(rest)
        if not body:
            continue
        bb = body.encode("utf-8")
        bb, truncated = trunc_utf8(bb, MAX_BODY)
        desc = (a.get("desc") or "").strip() or make_desc(bb.decode("utf-8", "ignore"))
        desc = re.sub(r"\s+", " ", desc)
        db = desc.encode("utf-8")
        if len(db) > MAX_DESC:
            db, _ = trunc_utf8(db, MAX_DESC)
        items.append({
            "title": tb,
            "desc": db,
            "body": bb,
            "key": key,
            "flags": 1 if truncated else 0,
        })
    if not items:
        raise SystemExit("no articles to pack")
    items.sort(key=lambda it: (it["key"], it["title"]))

    # Postings in article-id order (article id = sorted title position).
    n = len(items)
    if pack_version >= 2:
        norm_titles = link_targets_from_titles({it["key"]: idx for idx, it in enumerate(items)})
        first_words = {k.split(b" ", 1)[0] for k in norm_titles}
        for idx, it in enumerate(items):
            it["links"] = compute_links(it["body"], idx, norm_titles, first_words)
        print("  links: %d across %d articles" %
              (sum(len(it["links"]) for it in items), n), file=sys.stderr)
    max_df = min(50000, max(200, n // 4))
    postings = {}  # token -> [last_doc, bytearray, df]
    for doc, it in enumerate(items):
        body_counts = {}
        for t in tokens_from_bytes(it["body"]):
            body_counts[t] = body_counts.get(t, 0) + 1
        title_set = set(tokens_from_bytes(it["title"]))
        terms = set(body_counts.keys()) | title_set
        for t in terms:
            tf = body_counts.get(t, 0)
            flag = 128 if t in title_set else 0
            meta = flag | (tf if tf < 127 else 127)
            rec = postings.get(t)
            if rec is None:
                rec = [0, bytearray(), 0]
                postings[t] = rec
            rec[1].extend(varint(doc - rec[0]))
            rec[1].extend(varint(meta))
            rec[0] = doc
            rec[2] += 1

    lemmas = []
    for t, (_, data, df) in postings.items():
        if df <= max_df:
            lemmas.append((t, df, bytes(data)))
    lemmas.sort(key=lambda x: x[0])
    lemma_count = len(lemmas)
    if lemma_count == 0:
        raise SystemExit("no searchable terms in these articles")

    meta = lang_b + name_b
    meta_off = HEADER_SIZE
    bodies_off = meta_off + len(meta)
    body_off = bodies_off
    body_offsets = []
    for it in items:
        body_offsets.append(body_off)
        body_off += len(it["body"])
    title_idx_off = body_off
    titles_off = title_idx_off + 4 * n
    title_rec_offsets = []
    rec_off = 0
    for it in items:
        title_rec_offsets.append(rec_off)
        rec_off += 24 + len(it["title"]) + len(it["desc"])
    titles_end = titles_off + rec_off
    lemma_idx_off = titles_end
    lemmas_off = lemma_idx_off + 4 * lemma_count
    lemma_rec_offsets = []
    rec_off = 0
    for t, df, data in lemmas:
        lemma_rec_offsets.append(rec_off)
        rec_off += 24 + len(t)
    lemmas_end = lemmas_off + rec_off
    hash_idx_off = lemmas_end
    postings_off = hash_idx_off + 8 * lemma_count
    post_sizes = [len(x[2]) for x in lemmas]
    if pack_version >= 2:
        link_idx_off = postings_off + sum(post_sizes)
        links_off = link_idx_off + 4 * n
        link_rec_offsets = []
        rec_off = 0
        for it in items:
            link_rec_offsets.append(rec_off)
            rec_off += 4 + 12 * len(it.get("links", []))
        file_size = links_off + rec_off
    else:
        link_idx_off = 0
        links_off = 0
        file_size = postings_off + sum(post_sizes)

    tmp = out_path + ".tmp"
    if os.path.exists(tmp):
        os.remove(tmp)
    with open(tmp, "wb") as f:
        f.write(b"\0" * HEADER_SIZE)
        f.write(meta)
        for it in items:
            f.write(it["body"])
        for off in title_rec_offsets:
            f.write(struct.pack("<I", off))
        for i, it in enumerate(items):
            f.write(struct.pack("<HHIQII", len(it["title"]), len(it["desc"]),
                                len(it["body"]), body_offsets[i], it["flags"], 0))
            f.write(it["title"])
            f.write(it["desc"])
        for off in lemma_rec_offsets:
            f.write(struct.pack("<I", off))
        post_off_abs = postings_off
        for i, (t, df, data) in enumerate(lemmas):
            f.write(struct.pack("<HHIQII", len(t), 0, df, post_off_abs, len(data), 0))
            f.write(t)
            post_off_abs += len(data)
        hashes = sorted(((fnv1a32(t), i, t) for i, (t, _, _) in enumerate(lemmas)),
                        key=lambda x: (x[0], x[2]))
        for h, i, _t in hashes:
            f.write(struct.pack("<II", h, i))
        for t, df, data in lemmas:
            f.write(data)
        if pack_version >= 2:
            for off in link_rec_offsets:
                f.write(struct.pack("<I", off))
            for it in items:
                links = it.get("links", [])
                f.write(struct.pack("<HH", len(links), 0))
                for (start, length, target) in links:
                    f.write(struct.pack("<III", start, length, target))
        assert f.tell() == file_size, (f.tell(), file_size)
        f.seek(0)
        header = struct.pack(
            "<8sIIIIIIQQQQQQQQQQ",
            MAGIC, pack_version, HEADER_SIZE, len(lang_b), len(name_b), n, lemma_count,
            meta_off, titles_off, title_idx_off, lemmas_off, lemma_idx_off,
            hash_idx_off, postings_off, file_size, link_idx_off, links_off,
        )
        f.write(header)
        f.write(b"\0" * (HEADER_SIZE - len(header)))
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, out_path)
    total_postings = sum(x[1] for x in lemmas)
    total_links = sum(len(it.get("links", [])) for it in items)
    print("wrote %s: %d articles, %d terms, %d postings, %d links, %d bytes (v%d)" %
          (out_path, n, lemma_count, total_postings, total_links, file_size, pack_version))


# ------------------------------------------------------------ relink (v1->v2)

_RL = {}


def _relink_load_meta(path):
    with open(path, "rb") as f:
        hdr = f.read(HEADER_SIZE)
        (magic, ver, hs, ll, nl, n, lc) = struct.unpack("<8sIIIIII", hdr[:32])
        if magic != MAGIC or hs != HEADER_SIZE or n <= 0:
            raise SystemExit("not a .moswiki pack")
        (meta_off, titles_off, title_idx_off, lemmas_off, lemma_idx_off,
         hash_idx_off, postings_off, file_size) = struct.unpack("<8Q", hdr[32:96])
        link_idx_off = struct.unpack("<Q", hdr[96:104])[0] if ver >= 2 else 0
        f.seek(title_idx_off)
        offs = struct.unpack("<%dI" % n, f.read(4 * n))
        f.seek(titles_off)
        treg = f.read(lemma_idx_off - titles_off)
    keys = []
    recs = []
    for i in range(n):
        o = offs[i]
        tl, dl, bl = struct.unpack_from("<HHI", treg, o)
        boff = struct.unpack_from("<Q", treg, o + 8)[0]
        title = treg[o + 24:o + 24 + tl].decode("utf-8", "ignore")
        keys.append(norm_key(title))
        recs.append((title, bl, boff))
    norm = link_targets_from_titles({k: i for i, k in enumerate(keys)})
    first = {k.split(b" ", 1)[0] for k in norm}
    old_end = file_size if ver < 2 else link_idx_off
    return {
        "hdr": hdr, "ver": ver, "n": n, "recs": recs, "norm": norm, "first": first,
        "old_end": old_end, "meta_off": meta_off, "titles_off": titles_off,
        "title_idx_off": title_idx_off, "lemmas_off": lemmas_off,
        "lemma_idx_off": lemma_idx_off, "hash_idx_off": hash_idx_off,
        "postings_off": postings_off,
    }


def _relink_init(path):
    _RL.update(_relink_load_meta(path))
    _RL["f"] = open(path, "rb")


def _relink_chunk(ids):
    f = _RL["f"]
    recs = _RL["recs"]
    norm = _RL["norm"]
    first = _RL["first"]
    out = []
    for i in ids:
        _title, bl, boff = recs[i]
        f.seek(boff)
        body = f.read(bl)
        links = compute_links(body, i, norm, first)
        blob = bytearray(struct.pack("<HH", len(links), 0))
        for (s, length, target) in links:
            blob += struct.pack("<III", s, length, target)
        out.append(bytes(blob))
    return out


def relink_pack(src_path, out_path, jobs=0):
    """Write a v2 pack from an existing v1 (or v2) pack without re-reading
    sources: every v1 section is copied unchanged and link index/records are
    appended, computed in parallel from the stored article bodies."""
    meta = _relink_load_meta(src_path)
    n = meta["n"]
    if jobs <= 0:
        jobs = min(12, os.cpu_count() or 1)
    if jobs < 1:
        jobs = 1
    chunk = 2000
    chunks = [list(range(a, min(a + chunk, n))) for a in range(0, n, chunk)]
    rec_tmp = out_path + ".rec.tmp"
    link_idx = []
    total_links = 0
    with open(rec_tmp, "wb") as rf:
        if jobs == 1:
            _relink_init(src_path)
            results = (_relink_chunk(c) for c in chunks)
            pool = None
        else:
            pool = multiprocessing.Pool(processes=jobs, initializer=_relink_init,
                                        initargs=(src_path,))
            results = pool.imap(_relink_chunk, chunks)
        done = 0
        rec_off = 0
        for blobs in results:
            for blob in blobs:
                link_idx.append(rec_off)
                rf.write(blob)
                rec_off += len(blob)
                if len(blob) >= 4:
                    total_links += struct.unpack_from("<H", blob, 0)[0]
            done += len(blobs)
            if done % 20000 < chunk:
                print("  relinked %d/%d articles" % (done, n), file=sys.stderr)
        if pool is not None:
            pool.close()
            pool.join()
        rf.flush()
        rec_size = rec_off
    old_end = meta["old_end"]
    link_idx_off = old_end
    links_off = old_end + 4 * n
    file_size = links_off + rec_size
    tmp = out_path + ".tmp"
    if os.path.exists(tmp):
        os.remove(tmp)
    with open(src_path, "rb") as sf, open(tmp, "wb") as of:
        remaining = old_end
        while remaining > 0:
            buf = sf.read(min(4 * 1024 * 1024, remaining))
            if not buf:
                break
            of.write(buf)
            remaining -= len(buf)
        assert remaining == 0, "pack truncated"
        of.write(struct.pack("<%dI" % n, *link_idx))
        with open(rec_tmp, "rb") as rf:
            shutil.copyfileobj(rf, of, 4 * 1024 * 1024)
        assert of.tell() == file_size, (of.tell(), file_size)
        of.seek(0)
        (magic, _ver, hs, ll, nl, cnt, lc) = struct.unpack("<8sIIIIII", meta["hdr"][:32])
        header = struct.pack(
            "<8sIIIIIIQQQQQQQQQQ",
            magic, 2, hs, ll, nl, cnt, lc,
            meta["meta_off"], meta["titles_off"], meta["title_idx_off"],
            meta["lemmas_off"], meta["lemma_idx_off"], meta["hash_idx_off"],
            meta["postings_off"], file_size, link_idx_off, links_off,
        )
        of.write(header)
        of.write(b"\0" * (HEADER_SIZE - len(header)))
        of.flush()
        os.fsync(of.fileno())
    os.replace(tmp, out_path)
    os.remove(rec_tmp)
    print("wrote %s: %d articles, %d links, %d bytes (v2)" %
          (out_path, n, total_links, file_size))


def main(argv=None):
    ap = argparse.ArgumentParser(description="Build an offline Wikipedia pack (.moswiki)")
    sub = ap.add_subparsers(dest="cmd", required=True)

    def common(p):
        p.add_argument("--lang", default="en", help="edition code: " + ", ".join(LANGS))
        p.add_argument("--name", default="Offline Wikipedia", help="pack name shown in the app")
        p.add_argument("--out", required=True, help="output .moswiki file")
        p.add_argument("--pack-version", type=int, choices=(1, 2), default=2,
                       help="2 (default) adds inline article links; 1 is text only")

    pf = sub.add_parser("folder", help="pack .txt/.md articles from a directory")
    common(pf)
    pf.add_argument("dir")

    pa = sub.add_parser("api", help="fetch articles from Wikipedia on this PC")
    common(pa)
    pa.add_argument("--titles", action="append", help="file with one article title per line")
    pa.add_argument("--queries", action="append", help="file with one search query per line")
    pa.add_argument("--title", action="append", help="one article title")
    pa.add_argument("--limit", type=int, default=0)

    pz = sub.add_parser("zim", help="convert a Kiwix .zim archive")
    common(pz)
    pz.add_argument("--limit", type=int, default=0)
    pz.add_argument("zim")

    pr = sub.add_parser("relink", help="add inline links to an existing pack (v1 -> v2)")
    pr.add_argument("--out", required=True, help="output v2 .moswiki file")
    pr.add_argument("--jobs", type=int, default=0, help="worker processes (default: up to 12)")
    pr.add_argument("src", help="existing .moswiki pack")

    args = ap.parse_args(argv)
    if args.cmd == "relink":
        relink_pack(args.src, args.out, args.jobs)
        return
    if args.cmd == "folder":
        arts = source_folder(args.dir)
    elif args.cmd == "api":
        arts = source_api(args.lang, args.titles, args.queries, args.title)
    else:
        arts = source_zim(args.zim, args.limit)
    if args.cmd == "api" and args.limit:
        arts = arts[: args.limit]
    build_pack(args.out, args.lang, args.name, arts, args.pack_version)


if __name__ == "__main__":
    main()
