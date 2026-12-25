/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Compact JSON codec for /system/users.json (version 1).  Only salted PIN
 * hashes are ever serialized; no plaintext PIN or session state is stored.
 */

#include "identity.h"

#include <string.h>

typedef struct {
    char *buf;
    unsigned long cap;
    unsigned long len;
    int overflow;
} fmt_t;

static void fmt_char(fmt_t *f, char c) {
    if (f->len + 1 < f->cap) {
        f->buf[f->len++] = c;
    } else {
        f->overflow = 1;
    }
}

static void fmt_text(fmt_t *f, const char *text) {
    if (!text) {
        return;
    }
    while (*text) {
        fmt_char(f, *text++);
    }
}

static void fmt_u64(fmt_t *f, uint64_t value) {
    char digits[24];
    int n = 0;
    if (value == 0) {
        fmt_char(f, '0');
        return;
    }
    while (value > 0 && n < (int)sizeof(digits)) {
        digits[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        fmt_char(f, digits[--n]);
    }
}

static void fmt_string(fmt_t *f, const char *text) {
    fmt_char(f, '"');
    if (text) {
        for (unsigned long i = 0; text[i]; i++) {
            unsigned char c = (unsigned char)text[i];
            if (c == '"' || c == '\\') {
                fmt_char(f, '\\');
                fmt_char(f, (char)c);
            } else if (c == '\n') {
                fmt_text(f, "\\n");
            } else if (c == '\r') {
                fmt_text(f, "\\r");
            } else if (c == '\t') {
                fmt_text(f, "\\t");
            } else if (c < 0x20) {
                static const char hex[] = "0123456789abcdef";
                fmt_text(f, "\\u00");
                fmt_char(f, hex[(c >> 4) & 0xf]);
                fmt_char(f, hex[c & 0xf]);
            } else {
                fmt_char(f, (char)c);
            }
        }
    }
    fmt_char(f, '"');
}

static const char *role_name(uint8_t role) {
    switch (role) {
    case OA_ROLE_ADMIN:
        return "admin";
    case OA_ROLE_GUEST:
        return "guest";
    default:
        return "standard";
    }
}

int identity_store_format(const oa_user_t *users, int user_count,
                          uint32_t next_uid, char *buf,
                          unsigned long cap, unsigned long *out_len) {
    if (!buf || cap == 0 || user_count < 0 ||
        user_count > OA_IDENTITY_MAX_USERS || (user_count > 0 && !users)) {
        return OA_AUTH_EINVAL;
    }
    fmt_t f;
    f.buf = buf;
    f.cap = cap;
    f.len = 0;
    f.overflow = 0;
    buf[0] = 0;
    fmt_text(&f, "{\"version\":1,\"next_uid\":");
    fmt_u64(&f, next_uid);
    fmt_text(&f, ",\"default_uid\":");
    fmt_u64(&f, OA_UID_USER_MIN);
    fmt_text(&f, ",\"users\":[");
    for (int i = 0; i < user_count; i++) {
        const oa_user_t *u = &users[i];
        if (i > 0) {
            fmt_char(&f, ',');
        }
        fmt_text(&f, "{\"uid\":");
        fmt_u64(&f, u->uid);
        fmt_text(&f, ",\"name\":");
        fmt_string(&f, u->name);
        fmt_text(&f, ",\"display\":");
        fmt_string(&f, u->display);
        fmt_text(&f, ",\"role\":");
        fmt_string(&f, role_name(u->role));
        fmt_text(&f, ",\"auto_login\":");
        fmt_text(&f, u->auto_login ? "true" : "false");
        fmt_text(&f, ",\"disabled\":");
        fmt_text(&f, u->disabled ? "true" : "false");
        fmt_text(&f, ",\"avatar\":");
        fmt_string(&f, u->avatar);
        fmt_text(&f, ",\"pin_salt\":");
        fmt_string(&f, u->pin_salt);
        fmt_text(&f, ",\"pin_hash\":");
        fmt_string(&f, u->pin_hash);
        fmt_text(&f, ",\"pin_iters\":");
        fmt_u64(&f, u->pin_iters);
        fmt_char(&f, '}');
    }
    fmt_text(&f, "]}");
    if (f.overflow || f.len + 1 > cap) {
        return OA_AUTH_ENOSPC;
    }
    buf[f.len] = 0;
    if (out_len) {
        *out_len = f.len;
    }
    return OA_AUTH_OK;
}

typedef struct {
    const char *buf;
    unsigned long len;
    unsigned long pos;
} parse_t;

static void skip_ws(parse_t *p) {
    while (p->pos < p->len) {
        char c = p->buf[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->pos++;
        } else {
            break;
        }
    }
}

static int expect_char(parse_t *p, char want) {
    skip_ws(p);
    if (p->pos >= p->len || p->buf[p->pos] != want) {
        return OA_AUTH_EINVAL;
    }
    p->pos++;
    return OA_AUTH_OK;
}

static int parse_string(parse_t *p, char *out, unsigned long cap) {
    skip_ws(p);
    if (p->pos >= p->len || p->buf[p->pos] != '"') {
        return OA_AUTH_EINVAL;
    }
    p->pos++;
    unsigned long n = 0;
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->buf[p->pos++];
        if (c == '"') {
            if (out && cap) {
                out[n] = 0;
            }
            return OA_AUTH_OK;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                return OA_AUTH_EINVAL;
            }
            c = (unsigned char)p->buf[p->pos++];
            if (c == 'b') {
                c = '\b';
            } else if (c == 'f') {
                c = '\f';
            } else if (c == 'n') {
                c = '\n';
            } else if (c == 'r') {
                c = '\r';
            } else if (c == 't') {
                c = '\t';
            } else if (c == 'u') {
                if (p->pos + 4 > p->len) {
                    return OA_AUTH_EINVAL;
                }
                unsigned int value = 0;
                for (int i = 0; i < 4; i++) {
                    char h = p->buf[p->pos++];
                    value <<= 4;
                    if (h >= '0' && h <= '9') {
                        value |= (unsigned int)(h - '0');
                    } else if (h >= 'a' && h <= 'f') {
                        value |= (unsigned int)(h - 'a' + 10);
                    } else if (h >= 'A' && h <= 'F') {
                        value |= (unsigned int)(h - 'A' + 10);
                    } else {
                        return OA_AUTH_EINVAL;
                    }
                }
                if (value > 0x7f) {
                    return OA_AUTH_EINVAL;
                }
                c = (unsigned char)value;
            } else if (c != '"' && c != '\\' && c != '/') {
                return OA_AUTH_EINVAL;
            }
        } else if (c < 0x20) {
            return OA_AUTH_EINVAL;
        }
        if (out && cap && n + 1 < cap) {
            out[n++] = (char)c;
        } else if (out && cap) {
            /* consume but reject overflow below */
            return OA_AUTH_ENOSPC;
        }
    }
    return OA_AUTH_EINVAL;
}

static int parse_u64(parse_t *p, uint64_t *out) {
    skip_ws(p);
    if (p->pos >= p->len || p->buf[p->pos] < '0' ||
        p->buf[p->pos] > '9') {
        return OA_AUTH_EINVAL;
    }
    uint64_t value = 0;
    int digits = 0;
    while (p->pos < p->len && p->buf[p->pos] >= '0' &&
           p->buf[p->pos] <= '9') {
        uint64_t digit = (uint64_t)(p->buf[p->pos] - '0');
        if (value > (UINT64_MAX - digit) / 10U) {
            return OA_AUTH_EINVAL;
        }
        value = value * 10U + digit;
        digits++;
        p->pos++;
    }
    if (digits == 0) {
        return OA_AUTH_EINVAL;
    }
    *out = value;
    return OA_AUTH_OK;
}

static int parse_bool(parse_t *p, uint8_t *out) {
    skip_ws(p);
    if (p->pos + 4 <= p->len &&
        strncmp(&p->buf[p->pos], "true", 4) == 0) {
        p->pos += 4;
        *out = 1;
        return OA_AUTH_OK;
    }
    if (p->pos + 5 <= p->len &&
        strncmp(&p->buf[p->pos], "false", 5) == 0) {
        p->pos += 5;
        *out = 0;
        return OA_AUTH_OK;
    }
    uint64_t number = 0;
    int rc = parse_u64(p, &number);
    if (rc != OA_AUTH_OK || number > 1) {
        return OA_AUTH_EINVAL;
    }
    *out = (uint8_t)number;
    return OA_AUTH_OK;
}

static int skip_value(parse_t *p);

static int skip_string(parse_t *p) {
    skip_ws(p);
    if (p->pos >= p->len || p->buf[p->pos] != '"') {
        return OA_AUTH_EINVAL;
    }
    p->pos++;
    while (p->pos < p->len) {
        char c = p->buf[p->pos++];
        if (c == '"') {
            return OA_AUTH_OK;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                return OA_AUTH_EINVAL;
            }
            if (p->buf[p->pos] == 'u') {
                if (p->pos + 5 > p->len) {
                    return OA_AUTH_EINVAL;
                }
                p->pos += 5;
            } else {
                p->pos++;
            }
        }
    }
    return OA_AUTH_EINVAL;
}

static int skip_value(parse_t *p) {
    skip_ws(p);
    if (p->pos >= p->len) {
        return OA_AUTH_EINVAL;
    }
    char c = p->buf[p->pos];
    if (c == '"') {
        return skip_string(p);
    }
    if (c == '{') {
        p->pos++;
        skip_ws(p);
        if (p->pos < p->len && p->buf[p->pos] == '}') {
            p->pos++;
            return OA_AUTH_OK;
        }
        for (;;) {
            int rc = skip_string(p);
            if (rc != OA_AUTH_OK) {
                return rc;
            }
            rc = expect_char(p, ':');
            if (rc != OA_AUTH_OK) {
                return rc;
            }
            rc = skip_value(p);
            if (rc != OA_AUTH_OK) {
                return rc;
            }
            skip_ws(p);
            if (p->pos < p->len && p->buf[p->pos] == ',') {
                p->pos++;
                continue;
            }
            return expect_char(p, '}');
        }
    }
    if (c == '[') {
        p->pos++;
        skip_ws(p);
        if (p->pos < p->len && p->buf[p->pos] == ']') {
            p->pos++;
            return OA_AUTH_OK;
        }
        for (;;) {
            int rc = skip_value(p);
            if (rc != OA_AUTH_OK) {
                return rc;
            }
            skip_ws(p);
            if (p->pos < p->len && p->buf[p->pos] == ',') {
                p->pos++;
                continue;
            }
            return expect_char(p, ']');
        }
    }
    while (p->pos < p->len) {
        char ch = p->buf[p->pos];
        if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' ||
            ch == '\t' || ch == '\n' || ch == '\r') {
            return OA_AUTH_OK;
        }
        p->pos++;
    }
    return OA_AUTH_OK;
}

static int parse_role(parse_t *p, uint8_t *out) {
    skip_ws(p);
    if (p->pos < p->len && p->buf[p->pos] == '"') {
        char text[16];
        int rc = parse_string(p, text, sizeof(text));
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        if (strcmp(text, "standard") == 0) {
            *out = OA_ROLE_STANDARD;
            return OA_AUTH_OK;
        }
        if (strcmp(text, "admin") == 0) {
            *out = OA_ROLE_ADMIN;
            return OA_AUTH_OK;
        }
        if (strcmp(text, "guest") == 0) {
            *out = OA_ROLE_GUEST;
            return OA_AUTH_OK;
        }
        return OA_AUTH_EINVAL;
    }
    uint64_t number = 0;
    int rc = parse_u64(p, &number);
    if (rc != OA_AUTH_OK || number > 2) {
        return OA_AUTH_EINVAL;
    }
    *out = (uint8_t)number;
    return OA_AUTH_OK;
}

static int parse_user(parse_t *p, oa_user_t *user) {
    memset(user, 0, sizeof(*user));
    user->pin_iters = OA_IDENTITY_PIN_ITERS_DEFAULT;
    int rc = expect_char(p, '{');
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    skip_ws(p);
    if (p->pos < p->len && p->buf[p->pos] == '}') {
        p->pos++;
        return OA_AUTH_EINVAL;
    }
    for (;;) {
        char key[24];
        rc = parse_string(p, key, sizeof(key));
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        rc = expect_char(p, ':');
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        if (strcmp(key, "uid") == 0) {
            uint64_t v = 0;
            rc = parse_u64(p, &v);
            if (rc != OA_AUTH_OK || v > 0xffffffffU) {
                return OA_AUTH_EINVAL;
            }
            user->uid = (uint32_t)v;
        } else if (strcmp(key, "name") == 0) {
            rc = parse_string(p, user->name, sizeof(user->name));
        } else if (strcmp(key, "display") == 0) {
            rc = parse_string(p, user->display, sizeof(user->display));
        } else if (strcmp(key, "role") == 0) {
            rc = parse_role(p, &user->role);
        } else if (strcmp(key, "auto_login") == 0) {
            rc = parse_bool(p, &user->auto_login);
        } else if (strcmp(key, "disabled") == 0) {
            rc = parse_bool(p, &user->disabled);
        } else if (strcmp(key, "avatar") == 0) {
            rc = parse_string(p, user->avatar, sizeof(user->avatar));
        } else if (strcmp(key, "pin_salt") == 0) {
            rc = parse_string(p, user->pin_salt, sizeof(user->pin_salt));
        } else if (strcmp(key, "pin_hash") == 0) {
            rc = parse_string(p, user->pin_hash, sizeof(user->pin_hash));
        } else if (strcmp(key, "pin_iters") == 0) {
            uint64_t v = 0;
            rc = parse_u64(p, &v);
            if (rc != OA_AUTH_OK) {
                return rc;
            }
            user->pin_iters = v;
        } else {
            rc = skip_value(p);
        }
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        skip_ws(p);
        if (p->pos < p->len && p->buf[p->pos] == ',') {
            p->pos++;
            continue;
        }
        return expect_char(p, '}');
    }
}

int identity_store_parse(const char *buf, unsigned long len,
                         oa_user_t *users, int max_users,
                         uint32_t *next_uid, int *out_count) {
    if (!buf || !users || max_users < 0 || !out_count) {
        return OA_AUTH_EINVAL;
    }
    if (max_users > OA_IDENTITY_MAX_USERS) {
        max_users = OA_IDENTITY_MAX_USERS;
    }
    parse_t p;
    p.buf = buf;
    p.len = len;
    p.pos = 0;
    int count = 0;
    uint32_t next = 0;
    int seen_version = 0;
    int seen_users = 0;

    int rc = expect_char(&p, '{');
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    skip_ws(&p);
    if (p.pos < p.len && p.buf[p.pos] == '}') {
        return OA_AUTH_EINVAL;
    }
    for (;;) {
        char key[24];
        rc = parse_string(&p, key, sizeof(key));
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        rc = expect_char(&p, ':');
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        if (strcmp(key, "version") == 0) {
            uint64_t v = 0;
            rc = parse_u64(&p, &v);
            if (rc != OA_AUTH_OK || v != 1) {
                return OA_AUTH_EINVAL;
            }
            seen_version = 1;
        } else if (strcmp(key, "next_uid") == 0) {
            uint64_t v = 0;
            rc = parse_u64(&p, &v);
            if (rc != OA_AUTH_OK || v > 0xffffffffU) {
                return OA_AUTH_EINVAL;
            }
            next = (uint32_t)v;
        } else if (strcmp(key, "default_uid") == 0) {
            uint64_t v = 0;
            rc = parse_u64(&p, &v);
            if (rc != OA_AUTH_OK) {
                return rc;
            }
        } else if (strcmp(key, "users") == 0) {
            seen_users = 1;
            rc = expect_char(&p, '[');
            if (rc != OA_AUTH_OK) {
                return rc;
            }
            skip_ws(&p);
            if (p.pos < p.len && p.buf[p.pos] == ']') {
                p.pos++;
            } else {
                for (;;) {
                    if (count >= max_users) {
                        return OA_AUTH_ENOSPC;
                    }
                    rc = parse_user(&p, &users[count]);
                    if (rc != OA_AUTH_OK) {
                        return rc;
                    }
                    oa_user_t *u = &users[count];
                    if (u->name[0] == 0 ||
                        strlen(u->pin_salt) != OA_IDENTITY_SALT_HEX ||
                        strlen(u->pin_hash) != OA_IDENTITY_HASH_HEX ||
                        u->pin_iters == 0 ||
                        !oa_auth_role_valid(u->role) ||
                        u->uid == OA_UID_GUEST || u->uid > OA_UID_GUEST) {
                        return OA_AUTH_EINVAL;
                    }
                    if (u->display[0] == 0) {
                        strncpy(u->display, u->name,
                                sizeof(u->display) - 1);
                    }
                    for (int i = 0; i < count; i++) {
                        if (users[i].uid == u->uid ||
                            strcmp(users[i].name, u->name) == 0) {
                            return OA_AUTH_EBUSY;
                        }
                    }
                    count++;
                    skip_ws(&p);
                    if (p.pos < p.len && p.buf[p.pos] == ',') {
                        p.pos++;
                        continue;
                    }
                    rc = expect_char(&p, ']');
                    break;
                }
                if (rc != OA_AUTH_OK) {
                    return rc;
                }
            }
        } else {
            rc = skip_value(&p);
        }
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        skip_ws(&p);
        if (p.pos < p.len && p.buf[p.pos] == ',') {
            p.pos++;
            continue;
        }
        rc = expect_char(&p, '}');
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        break;
    }
    skip_ws(&p);
    if (p.pos != p.len || !seen_version || !seen_users) {
        return OA_AUTH_EINVAL;
    }
    if (next < OA_UID_USER_MIN) {
        next = OA_UID_USER_MIN;
    }
    for (int i = 0; i < count; i++) {
        if (users[i].uid >= next) {
            next = users[i].uid + 1;
        }
    }
    if (next_uid) {
        *next_uid = next;
    }
    *out_count = count;
    return OA_AUTH_OK;
}
