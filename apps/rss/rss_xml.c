/* rss_xml.c - a small, forgiving RSS/Atom reader.
 *
 * It walks the document once, keeps the first channel/feed title, and for each
 * <item> (RSS) or <entry> (Atom) captures title, link, date, summary/content
 * and guid. Field bodies may be CDATA, escaped text or inline HTML; summaries
 * go through the same text stripper the article view uses. Namespace prefixes
 * are ignored (dc:date, content:encoded both work).
 */
#include "rss_xml.h"

#include <string.h>

#include "rss_html.h"
#include "rss_util.h"

#define FIELD_MAX 16384
#define TITLE_RAW_MAX 2048
#define LINK_RAW_MAX 1024
#define DATE_RAW_MAX 96
#define GUID_RAW_MAX 512

static char g_field[FIELD_MAX];
static char g_decoded[FIELD_MAX];

/* Feeds sometimes escape their HTML twice (Atom title type="html" inside XML,
 * escaped <p> in descriptions). Decode once before stripping only when the
 * escaped text really is markup, so "5 &lt; 10" stays a comparison. */
static bool HasEscapedMarkup(const char* s) {
    static const char* const kTags[] = {"&lt;p",     "&lt;br",    "&lt;div",  "&lt;span",
                                        "&lt;b&gt;", "&lt;b ",    "&lt;i&gt;", "&lt;em",
                                        "&lt;strong", "&lt;a ",   "&lt;li",   "&lt;ul",
                                        "&lt;ol",    "&lt;h1",    "&lt;h2",   "&lt;h3",
                                        "&lt;h4",    "&lt;h5",    "&lt;h6",   "&lt;img",
                                        "&lt;blockquote", "&lt;table", "&lt;tr", "&lt;td",
                                        "&lt;figure", "&lt;code", "&lt;pre"};
    if (s == NULL) {
        return false;
    }
    for (int i = 0; i < (int)(sizeof(kTags) / sizeof(kTags[0])); ++i) {
        if (ru_strstr(s, kTags[i]) != NULL) {
            return true;
        }
    }
    return false;
}

static char Lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool NameEq(const char* a, const char* b) {
    while (*a != '\0' && *b != '\0') {
        if (Lower(*a) != Lower(*b)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static const char* Local(const char* name) {
    const char* colon = strchr(name, ':');
    return colon != NULL ? colon + 1 : name;
}

static int MonthFromName(const char* s, int len) {
    static const char* const kMonths[12] = {"jan", "feb", "mar", "apr", "may", "jun",
                                            "jul", "aug", "sep", "oct", "nov", "dec"};
    if (len < 3) {
        return 0;
    }
    for (int i = 0; i < 12; ++i) {
        int j = 0;
        while (j < 3 && Lower(s[j]) == kMonths[i][j]) {
            ++j;
        }
        if (j == 3) {
            return i + 1;
        }
    }
    return 0;
}

static int Digits(const char* s, int n, int* pos) {
    int v = 0;
    int start = *pos;
    while (*pos < n && s[*pos] >= '0' && s[*pos] <= '9') {
        v = v * 10 + (s[*pos] - '0');
        if (v > 100000) {
            v = 100000;
        }
        ++*pos;
    }
    return *pos > start ? v : -1;
}

static int32_t ParseIso(const char* s) {
    int n = ru_len(s);
    int pos = 0;
    int y = Digits(s, n, &pos);
    if (y < 0 || pos >= n || s[pos] != '-') {
        return 0;
    }
    ++pos;
    int m = Digits(s, n, &pos);
    if (m < 0 || pos >= n || s[pos] != '-') {
        return 0;
    }
    ++pos;
    int d = Digits(s, n, &pos);
    if (d < 0) {
        return 0;
    }
    int hh = 0;
    int mm = 0;
    int ss = 0;
    int32_t zone = 0;
    bool have_time = false;
    if (pos < n && (s[pos] == 'T' || s[pos] == 't' || s[pos] == ' ')) {
        ++pos;
        have_time = true;
        hh = Digits(s, n, &pos);
        if (hh < 0 || pos >= n || s[pos] != ':') {
            return 0;
        }
        ++pos;
        mm = Digits(s, n, &pos);
        if (mm < 0) {
            return 0;
        }
        if (pos < n && s[pos] == ':') {
            ++pos;
            ss = Digits(s, n, &pos);
            if (ss < 0) {
                ss = 0;
            }
        }
        if (pos < n && s[pos] == '.') {
            ++pos;
            while (pos < n && s[pos] >= '0' && s[pos] <= '9') {
                ++pos;
            }
        }
    }
    (void)have_time;
    if (pos < n) {
        if (s[pos] == 'Z' || s[pos] == 'z') {
            zone = 0;
        } else if (s[pos] == '+' || s[pos] == '-') {
            int sign = s[pos] == '-' ? -1 : 1;
            ++pos;
            int start = pos;
            int v = Digits(s, n, &pos);
            int zh = 0;
            int zm = 0;
            if (pos < n && s[pos] == ':') {
                zh = v >= 0 ? v : 0;
                ++pos;
                zm = Digits(s, n, &pos);
                if (zm < 0) {
                    zm = 0;
                }
            } else if (v >= 0) {
                int digits = pos - start;
                if (digits <= 2) {
                    zh = v;
                } else {
                    zh = v / 100;
                    zm = v % 100;
                }
            }
            zone = (int32_t)sign * (int32_t)(zh * 3600 + zm * 60);
        }
    }
    if (m < 1 || m > 12 || d < 1 || d > 31 || hh > 23 || mm > 59 || ss > 60) {
        return 0;
    }
    int32_t days = ru_days_from_civil(y, (unsigned)m, (unsigned)d);
    int32_t t = days * 86400 + hh * 3600 + mm * 60 + ss - zone;
    return t > 0 ? t : 0;
}

static int32_t ZoneOffset(const char* s, int len) {
    if (len == 1 && (s[0] == 'Z' || s[0] == 'z')) {
        return 0;
    }
    if (len >= 3 && (NameEq(s, "GMT") || NameEq(s, "UTC") || NameEq(s, "UT"))) {
        return 0;
    }
    static const struct {
        const char* name;
        int32_t off;
    } kZones[] = {{"EST", -5}, {"EDT", -4}, {"CST", -6}, {"CDT", -5}, {"MST", -7},
                  {"MDT", -6}, {"PST", -8}, {"PDT", -7}, {"BST", 1},  {"CET", 1},
                  {"CEST", 2}, {"IST", 5},  {"JST", 9},  {"AEST", 10}};
    for (int i = 0; i < (int)(sizeof(kZones) / sizeof(kZones[0])); ++i) {
        if ((int)strlen(kZones[i].name) == len) {
            int j = 0;
            while (j < len && Lower(s[j]) == Lower(kZones[i].name[j])) {
                ++j;
            }
            if (j == len) {
                return kZones[i].off * 3600;
            }
        }
    }
    return 0;
}

int32_t rss_parse_date(const char* s) {
    if (s == NULL) {
        return 0;
    }
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    int len = ru_len(s);
    if (len < 8) {
        return 0;
    }
    /* ISO 8601 starts with a 4-digit year and a dash. */
    if (s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9' && s[2] >= '0' && s[2] <= '9' &&
        s[3] >= '0' && s[3] <= '9' && s[4] == '-') {
        return ParseIso(s);
    }
    /* RFC 822: [Www,] DD Mon YYYY HH:MM[:SS] ZONE */
    int day = 0, month = 0, year = 0;
    int hh = 0, mm = 0, ss = 0;
    int32_t zone = 0;
    bool have_time = false;
    char token[24];
    int ti = 0;
    for (int i = 0; i <= len; ++i) {
        char c = i < len ? s[i] : ' ';
        if (c == ',' || c == ' ' || c == '\t' || c == '\r' || c == '\n' || i == len) {
            token[ti] = '\0';
            if (ti > 0) {
                int tl = ti;
                int m = MonthFromName(token, tl);
                if (m > 0 && month == 0) {
                    month = m;
                } else if (strchr(token, ':') != NULL) {
                    int p = 0;
                    int a = Digits(token, tl, &p);
                    if (a >= 0) {
                        hh = a;
                        if (p < tl && token[p] == ':') {
                            ++p;
                            int b = Digits(token, tl, &p);
                            mm = b >= 0 ? b : 0;
                            if (p < tl && token[p] == ':') {
                                ++p;
                                int d2 = Digits(token, tl, &p);
                                ss = d2 >= 0 ? d2 : 0;
                            }
                        }
                        have_time = true;
                    }
                } else if (token[0] == '+' || token[0] == '-') {
                    int sign = token[0] == '-' ? -1 : 1;
                    int p = 1;
                    int start = p;
                    int v = Digits(token, tl, &p);
                    int zh = 0;
                    int zm = 0;
                    if (p < tl && token[p] == ':') {
                        zh = v >= 0 ? v : 0;
                        ++p;
                        zm = Digits(token, tl, &p);
                        if (zm < 0) {
                            zm = 0;
                        }
                    } else if (v >= 0) {
                        int digits = p - start;
                        if (digits <= 2) {
                            zh = v;
                        } else {
                            zh = v / 100;
                            zm = v % 100;
                        }
                    }
                    zone = (int32_t)sign * (int32_t)(zh * 3600 + zm * 60);
                } else if (token[0] >= '0' && token[0] <= '9') {
                    int p = 0;
                    int v = Digits(token, tl, &p);
                    if (v >= 0 && p == tl) {
                        if (day == 0 && v <= 31) {
                            day = v;
                        } else if (year == 0 && tl >= 3) {
                            year = v;
                            if (year < 100) {
                                year += year < 70 ? 2000 : 1900;
                            }
                        }
                    }
                } else {
                    int32_t z = ZoneOffset(token, tl);
                    if (z != 0 || !have_time) {
                        zone = z;
                    }
                }
                ti = 0;
            }
            if (i == len) {
                break;
            }
            continue;
        }
        if (ti < (int)sizeof(token) - 1) {
            token[ti++] = c;
        }
    }
    if (day == 0 && month == 0) {
        return 0;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return 0;
    }
    if (year < 1970 || year > 3000) {
        year = 1970;
    }
    int32_t days = ru_days_from_civil(year, (unsigned)month, (unsigned)day);
    int32_t t = days * 86400 + hh * 3600 + mm * 60 + ss - zone;
    return t > 0 ? t : 0;
}

/* ------------------------------------------------------------ tag helpers */

typedef struct {
    char name[32];
    bool closing;
    bool self;
    int start; /* index of '<' */
    int after; /* index after '>' */
} Tag;

static bool ReadTag(const char* x, int len, int i, Tag* t) {
    if (i >= len || x[i] != '<') {
        return false;
    }
    t->start = i;
    int j = i + 1;
    t->closing = false;
    if (j < len && x[j] == '/') {
        t->closing = true;
        ++j;
    }
    int ns = j;
    while (j < len && x[j] != '>' && x[j] != '/' && x[j] != ' ' && x[j] != '\t' && x[j] != '\r' &&
           x[j] != '\n') {
        ++j;
    }
    int nl = j - ns;
    if (nl <= 0 || nl >= (int)sizeof(t->name)) {
        return false;
    }
    for (int k = 0; k < nl; ++k) {
        t->name[k] = x[ns + k];
    }
    t->name[nl] = '\0';
    int k = ns + nl;
    while (k < len && x[k] != '>') {
        ++k;
    }
    if (k >= len) {
        return false;
    }
    t->self = (k > 0 && x[k - 1] == '/');
    t->after = k + 1;
    return true;
}

/* Find an attribute value in the opening tag (between t->start and t->after). */
static bool AttrValue(const char* x, int len, const Tag* t, const char* attr, char* out, int cap) {
    int want = ru_len(attr);
    int i = t->start;
    while (i < t->after && i < len) {
        if (Lower(x[i]) == Lower(attr[0])) {
            int j = 0;
            while (j < want && i + j < t->after && Lower(x[i + j]) == Lower(attr[j])) {
                ++j;
            }
            if (j == want && i + j < t->after && (x[i + j] == '=' || x[i + j] == ' ')) {
                int k = i + want;
                while (k < t->after && (x[k] == ' ' || x[k] == '=')) {
                    ++k;
                }
                char quote = '\0';
                if (k < t->after && (x[k] == '"' || x[k] == '\'')) {
                    quote = x[k++];
                }
                int n = 0;
                while (k < t->after && n + 1 < cap) {
                    if (quote != '\0' ? x[k] == quote : (x[k] == ' ' || x[k] == '>')) {
                        break;
                    }
                    out[n++] = x[k++];
                }
                out[n] = '\0';
                return n > 0;
            }
        }
        ++i;
    }
    return false;
}

/* Copy the content of a field up to its closing tag, keeping CDATA and any
 * inline HTML verbatim. Returns the index after the closing tag. */
static int CaptureInner(const char* x, int len, int pos, const char* local, char* out, int cap, bool* over) {
    int n = 0;
    *over = false;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    while (pos < len) {
        if (x[pos] == '<') {
            if (pos + 8 < len && strncmp(x + pos, "<![CDATA[", 9) == 0) {
                pos += 9;
                while (pos < len && !(pos + 2 < len && x[pos] == ']' && x[pos + 1] == ']' && x[pos + 2] == '>')) {
                    if (n + 1 < cap) {
                        out[n++] = x[pos];
                    } else {
                        *over = true;
                    }
                    ++pos;
                }
                pos += 3;
                continue;
            }
            if (pos + 1 < len && x[pos + 1] == '/') {
                Tag t;
                if (ReadTag(x, len, pos, &t) && NameEq(Local(t.name), local)) {
                    pos = t.after;
                    break;
                }
            }
            if (pos + 3 < len && x[pos + 1] == '!' && x[pos + 2] == '-' && x[pos + 3] == '-') {
                pos += 4;
                while (pos + 2 < len && !(x[pos] == '-' && x[pos + 1] == '-' && x[pos + 2] == '>')) {
                    ++pos;
                }
                pos += 3;
                continue;
            }
            Tag t;
            int save = pos;
            if (ReadTag(x, len, pos, &t)) {
                int copy_len = t.after - save;
                for (int i = 0; i < copy_len; ++i) {
                    if (n + 1 < cap) {
                        out[n++] = x[save + i];
                    } else {
                        *over = true;
                    }
                }
                pos = t.after;
                continue;
            }
        }
        if (n + 1 < cap) {
            out[n++] = x[pos];
        } else {
            *over = true;
        }
        ++pos;
    }
    if (out != NULL && cap > 0) {
        out[n] = '\0';
    }
    return pos;
}

static bool IsLeaf(const char* local) {
    static const char* const kLeaves[] = {"title", "link",  "description", "summary", "content",
                                          "encoded", "pubdate", "published", "updated", "date",
                                          "guid",  "id"};
    for (int i = 0; i < (int)(sizeof(kLeaves) / sizeof(kLeaves[0])); ++i) {
        if (NameEq(local, kLeaves[i])) {
            return true;
        }
    }
    return false;
}

int rss_xml_parse(const char* xml, int len, RssFeedMeta* meta, RssItem* out, int max_items) {
    if (meta != NULL) {
        meta->title[0] = '\0';
    }
    if (xml == NULL || len <= 0 || out == NULL || max_items <= 0) {
        return 0;
    }

    static RssItem cur;
    static char link_fallback[LINK_RAW_MAX];
    static char guid[GUID_RAW_MAX];
    static char title_raw[TITLE_RAW_MAX];
    bool in_item = false;
    int count = 0;
    int i = 0;

    while (i < len) {
        if (xml[i] != '<') {
            ++i;
            continue;
        }
        if (i + 3 < len && xml[i + 1] == '!' && xml[i + 2] == '-' && xml[i + 3] == '-') {
            i += 4;
            while (i + 2 < len && !(xml[i] == '-' && xml[i + 1] == '-' && xml[i + 2] == '>')) {
                ++i;
            }
            i += 3;
            continue;
        }
        if (i + 1 < len && (xml[i + 1] == '?' || xml[i + 1] == '!')) {
            while (i < len && xml[i] != '>') {
                ++i;
            }
            ++i;
            continue;
        }
        Tag t;
        if (!ReadTag(xml, len, i, &t)) {
            ++i;
            continue;
        }
        i = t.after;
        const char* local = Local(t.name);

        if (t.closing) {
            if (in_item && (NameEq(local, "item") || NameEq(local, "entry"))) {
                if (cur.link[0] == '\0' && link_fallback[0] != '\0') {
                    ru_copy(cur.link, (int)sizeof(cur.link), link_fallback);
                }
                if (cur.link[0] == '\0' && ru_starts_ci(guid, "http")) {
                    ru_copy(cur.link, (int)sizeof(cur.link), guid);
                }
                if (cur.title[0] == '\0') {
                    cur.title[0] = '\0';
                }
                ru_key(cur.key, cur.link, cur.title, cur.feed);
                if (count < max_items) {
                    out[count++] = cur;
                }
                in_item = false;
            }
            continue;
        }

        if (!in_item && (NameEq(local, "item") || NameEq(local, "entry"))) {
            memset(&cur, 0, sizeof(cur));
            link_fallback[0] = '\0';
            guid[0] = '\0';
            in_item = true;
            continue;
        }

        if (!in_item) {
            /* feed-level title (channel or feed), first one wins */
            if (meta != NULL && meta->title[0] == '\0' && NameEq(local, "title") && !t.self) {
                bool over = false;
                int next = CaptureInner(xml, len, i, local, g_field, FIELD_MAX, &over);
                i = next;
                rh_strip_tags(g_field, (int)strlen(g_field), meta->title, (int)sizeof(meta->title));
                ru_trim(meta->title);
            }
            continue;
        }

        if (!IsLeaf(local)) {
            continue;
        }

        if (NameEq(local, "link")) {
            char href[LINK_RAW_MAX];
            href[0] = '\0';
            bool has_href = AttrValue(xml, len, &t, "href", href, (int)sizeof(href));
            char rel[24];
            rel[0] = '\0';
            (void)AttrValue(xml, len, &t, "rel", rel, (int)sizeof(rel));
            bool is_alt = (rel[0] == '\0' || ru_eq_ci(rel, "alternate"));
            if (t.self) {
                if (has_href) {
                    if (is_alt && cur.link[0] == '\0') {
                        ru_copy(cur.link, (int)sizeof(cur.link), href);
                    } else if (link_fallback[0] == '\0') {
                        ru_copy(link_fallback, (int)sizeof(link_fallback), href);
                    }
                }
                continue;
            }
            bool over = false;
            int next = CaptureInner(xml, len, i, local, g_field, FIELD_MAX, &over);
            i = next;
            ru_trim(g_field);
            if (g_field[0] != '\0') {
                rh_decode_entities(g_field, cur.link, (int)sizeof(cur.link));
                ru_trim(cur.link);
            } else if (has_href && cur.link[0] == '\0') {
                ru_copy(cur.link, (int)sizeof(cur.link), href);
            }
            continue;
        }

        if (NameEq(local, "guid")) {
            bool over = false;
            int next = CaptureInner(xml, len, i, local, g_field, FIELD_MAX, &over);
            i = next;
            rh_strip_tags(g_field, (int)strlen(g_field), guid, (int)sizeof(guid));
            ru_trim(guid);
            continue;
        }

        bool over = false;
        int next = CaptureInner(xml, len, i, local, g_field, FIELD_MAX, &over);
        i = next;

        if (NameEq(local, "title")) {
            if (HasEscapedMarkup(g_field)) {
                rh_decode_entities(g_field, g_decoded, FIELD_MAX);
                rh_strip_tags(g_decoded, (int)strlen(g_decoded), title_raw, (int)sizeof(title_raw));
            } else {
                rh_strip_tags(g_field, (int)strlen(g_field), title_raw, (int)sizeof(title_raw));
            }
            ru_trim(title_raw);
            if (title_raw[0] != '\0' && cur.title[0] == '\0') {
                ru_copy(cur.title, (int)sizeof(cur.title), title_raw);
            }
            continue;
        }
        if (NameEq(local, "pubdate") || NameEq(local, "published") || NameEq(local, "updated") ||
            NameEq(local, "date")) {
            int32_t when = rss_parse_date(g_field);
            if (when > 0) {
                bool updated = NameEq(local, "updated");
                if (cur.pub == 0 || (!updated && NameEq(local, "published"))) {
                    cur.pub = when;
                } else if (cur.pub == 0) {
                    cur.pub = when;
                }
            }
            continue;
        }
        /* description / summary / content:encoded / content */
        if (cur.summary[0] == '\0' || NameEq(local, "summary")) {
            bool trunc = false;
            if (HasEscapedMarkup(g_field)) {
                rh_decode_entities(g_field, g_decoded, FIELD_MAX);
                rh_html_to_text(g_decoded, (int)strlen(g_decoded), cur.summary, (int)sizeof(cur.summary),
                                &trunc);
            } else {
                rh_html_to_text(g_field, (int)strlen(g_field), cur.summary, (int)sizeof(cur.summary), &trunc);
            }
            ru_trim(cur.summary);
        }
    }
    return count;
}
