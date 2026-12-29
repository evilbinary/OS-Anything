#include "json.h"

#include <string.h>

int printf(const char *format, ...);

static int failures;

#define CHECK(cond) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static int parse(oa_json_doc_t *doc, oa_json_node_t *nodes, int cap,
                 const char *text) {
    return oa_json_parse(doc, nodes, cap, text, strlen(text));
}

int main(void) {
    oa_json_doc_t doc;
    oa_json_node_t nodes[48];
    char buf[64];
    unsigned long len = 0;
    long long ival = 0;
    int bval = 0;

    CHECK(parse(&doc, nodes, 48, "{\"ssid\":\"test\",\"psk\":\"pass\\nword\","
                                  "\"width\":20,\"he\":true,\"neg\":-42,"
                                  "\"big\":9223372036854775807,"
                                  "\"arr\":[1,2,3],\"obj\":{\"k\":\"v\"}}") ==
          OA_JSON_OK);
    int idx = oa_json_object_get(&doc, doc.root, "ssid");
    CHECK(idx >= 0);
    CHECK(oa_json_get_string(&doc, idx, buf, sizeof(buf), &len) == OA_JSON_OK);
    CHECK(strcmp(buf, "test") == 0 && len == 4);
    idx = oa_json_object_get(&doc, doc.root, "psk");
    CHECK(idx >= 0);
    CHECK(oa_json_get_string(&doc, idx, buf, sizeof(buf), &len) == OA_JSON_OK);
    CHECK(strcmp(buf, "pass\nword") == 0 && len == 9);
    idx = oa_json_object_get(&doc, doc.root, "width");
    CHECK(idx >= 0 && oa_json_get_int(&doc, idx, &ival) == OA_JSON_OK &&
          ival == 20);
    idx = oa_json_object_get(&doc, doc.root, "he");
    CHECK(idx >= 0 && oa_json_get_bool(&doc, idx, &bval) == OA_JSON_OK &&
          bval == 1);
    idx = oa_json_object_get(&doc, doc.root, "neg");
    CHECK(idx >= 0 && oa_json_get_int(&doc, idx, &ival) == OA_JSON_OK &&
          ival == -42);
    idx = oa_json_object_get(&doc, doc.root, "big");
    CHECK(idx >= 0 && oa_json_get_int(&doc, idx, &ival) == OA_JSON_OK &&
          ival == 9223372036854775807LL);
    idx = oa_json_object_get(&doc, doc.root, "arr");
    CHECK(idx >= 0);
    int elem = oa_json_array_get(&doc, idx, 2);
    CHECK(elem >= 0 && oa_json_get_int(&doc, elem, &ival) == OA_JSON_OK &&
          ival == 3);
    CHECK(oa_json_array_get(&doc, idx, 3) == OA_JSON_ENOTFOUND);
    idx = oa_json_object_get(&doc, doc.root, "obj");
    CHECK(idx >= 0);
    int k = oa_json_object_get(&doc, idx, "k");
    CHECK(k >= 0 && oa_json_get_string(&doc, k, buf, sizeof(buf), &len) ==
          OA_JSON_OK && strcmp(buf, "v") == 0);
    CHECK(oa_json_object_get(&doc, doc.root, "missing") ==
          OA_JSON_ENOTFOUND);

    CHECK(parse(&doc, nodes, 48, "{\"cn\":\"\\u4e2d\\u6587\","
                                  "\"emoji\":\"\\ud83d\\ude00\"}") ==
          OA_JSON_OK);
    idx = oa_json_object_get(&doc, doc.root, "cn");
    CHECK(idx >= 0 && oa_json_get_string(&doc, idx, buf, sizeof(buf), &len) ==
          OA_JSON_OK && strcmp(buf, "\xe4\xb8\xad\xe6\x96\x87") == 0 &&
          len == 6);
    idx = oa_json_object_get(&doc, doc.root, "emoji");
    CHECK(idx >= 0 && oa_json_get_string(&doc, idx, buf, sizeof(buf), &len) ==
          OA_JSON_OK && len == 4);
    CHECK(oa_json_get_string(&doc, idx, 0, 0, &len) == OA_JSON_OK && len == 4);
    CHECK(oa_json_get_string(&doc, idx, buf, 4, &len) == OA_JSON_ENOSPC);

    CHECK(parse(&doc, nodes, 48, "{\"v\":1.5,\"e\":2e3}") == OA_JSON_OK);
    idx = oa_json_object_get(&doc, doc.root, "v");
    CHECK(idx >= 0 && oa_json_get_int(&doc, idx, &ival) == OA_JSON_ERANGE);
    idx = oa_json_object_get(&doc, doc.root, "e");
    CHECK(idx >= 0 && oa_json_get_int(&doc, idx, &ival) == OA_JSON_ERANGE);
    idx = oa_json_object_get(&doc, doc.root, "v");
    CHECK(oa_json_get_bool(&doc, idx, &bval) == OA_JSON_ETYPE);

    CHECK(parse(&doc, nodes, 48, "[]") == OA_JSON_OK);
    CHECK(nodes[doc.root].type == OA_JSON_ARRAY);
    CHECK(parse(&doc, nodes, 48, "null") == OA_JSON_OK);
    CHECK(nodes[doc.root].type == OA_JSON_NULL);
    CHECK(parse(&doc, nodes, 48, "{\"a\":[true,false,null]}") == OA_JSON_OK);
    idx = oa_json_object_get(&doc, doc.root, "a");
    int b = oa_json_array_get(&doc, idx, 0);
    CHECK(b >= 0 && oa_json_get_bool(&doc, b, &bval) == OA_JSON_OK && bval == 1);
    b = oa_json_array_get(&doc, idx, 1);
    CHECK(b >= 0 && oa_json_get_bool(&doc, b, &bval) == OA_JSON_OK && bval == 0);

    CHECK(parse(&doc, nodes, 48, "") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "{") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "{\"a\":1,}") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "{a:1}") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "{\"a\":01}") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "{\"a\":1} extra") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "\"bad\\q\"") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "\"bad\n\"") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "\"\\ud800\"") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 48, "\"\\udc00\"") == OA_JSON_ESYNTAX);
    CHECK(parse(&doc, nodes, 4, "{\"a\":1,\"b\":2,\"c\":3,\"d\":4}") ==
          OA_JSON_ENOSPC);

    if (failures) {
        printf("%d json test failure(s)\n", failures);
        return 1;
    }
    printf("json tests ok\n");
    return 0;
}
