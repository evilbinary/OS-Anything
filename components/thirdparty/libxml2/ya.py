# coding:utf-8
# YiYiYa-eggs compatible libxml2 target script.  Upstream libxml2 keeps its
# C sources at the tree root while the eggs tree stored the pruned set under
# src/; this list matches eggs/libxml2/src/*.c.
target("xml2")
set_kind("static")

add_packages(get_config('default_libc'))

add_files(
    'HTMLparser.c',
    'HTMLtree.c',
    'SAX2.c',
    'buf.c',
    'catalog.c',
    'chvalid.c',
    'debugXML.c',
    'dict.c',
    'encoding.c',
    'entities.c',
    'error.c',
    'globals.c',
    'hash.c',
    'list.c',
    'parser.c',
    'parserInternals.c',
    'pattern.c',
    'threads.c',
    'tree.c',
    'uri.c',
    'valid.c',
    'xinclude.c',
    'xmlIO.c',
    'xmlmemory.c',
    'xmlreader.c',
    'xmlregexp.c',
    'xmlsave.c',
    'xmlstring.c',
    'xmlwriter.c',
    'xpath.c',
)

add_cflags('-DHAVE_CONFIG_H')

add_includedirs('./include', public=True)
add_includedirs('.', './src')
