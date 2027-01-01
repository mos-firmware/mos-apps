/* dict_license.c — WordNet 3.1 license and online/decoder attributions.
 *
 * The WordNet text is copied from the license at the top of the WordNet 3.1
 * data files (data.noun, data.verb, data.adj, data.adv). The same text ships in
 * assets/WordNet-LICENSE.txt for the data file and appears on the License
 * screen.
 */
#include "dict_license.h"

const char* dict_wordnet_attribution(void) {
    return "WordNet 3.1 Copyright 2011 by Princeton University. All rights reserved.";
}

const char* dict_wiktionary_attribution(void) {
    return "Online data: Free Dictionary API (dictionaryapi.dev), based on Wiktionary (CC BY-SA 3.0).";
}

const char* dict_inflate_attribution(void) {
    return "DEFLATE decoder adapted from puff.c (zlib), Copyright (C) 2002-2013 Mark Adler.";
}

const char* dict_wordnet_license_text(void) {
    return "WordNet 3.1\n"
           "Copyright 2011 by Princeton University. All rights reserved.\n"
           "\n"
           "This software and database is being provided to you, the LICENSEE, by\n"
           "Princeton University under the following license. By obtaining, using\n"
           "and/or copying this software and database, you agree that you have\n"
           "read, understood, and will comply with these terms and conditions.\n"
           "\n"
           "Permission to use, copy, modify and distribute this software and\n"
           "database and its documentation for any purpose and without fee or\n"
           "royalty is hereby granted, provided that you agree to comply with the\n"
           "following copyright notice and statements, including the disclaimer,\n"
           "and that the same appear on ALL copies of the software, database and\n"
           "documentation, including modifications that you make for internal\n"
           "use or for distribution.\n"
           "\n"
           "WordNet 3.1 Copyright 2011 by Princeton University. All rights reserved.\n"
           "\n"
           "THIS SOFTWARE AND DATABASE IS PROVIDED \"AS IS\" AND PRINCETON\n"
           "UNIVERSITY MAKES NO REPRESENTATIONS OR WARRANTIES, EXPRESS OR\n"
           "IMPLIED. BY WAY OF EXAMPLE, BUT NOT LIMITATION, PRINCETON\n"
           "UNIVERSITY MAKES NO REPRESENTATIONS OR WARRANTIES OF MERCHANTABILITY\n"
           "OR FITNESS FOR ANY PARTICULAR PURPOSE OR THAT THE USE OF THE\n"
           "LICENSED SOFTWARE, DATABASE OR DOCUMENTATION WILL NOT INFRINGE ANY\n"
           "THIRD PARTY PATENTS, COPYRIGHTS, TRADEMARKS OR OTHER RIGHTS.\n"
           "\n"
           "The name of Princeton University or Princeton may not be used in\n"
           "advertising or publicity pertaining to distribution of the software\n"
           "and/or database. Title to copyright in this software, database and\n"
           "any associated documentation shall at all times remain with\n"
           "Princeton University and LICENSEE agrees to preserve same.\n";
}
