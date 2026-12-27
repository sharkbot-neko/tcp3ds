#include "ar_engine.h"
#include "ar_memory.h"
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define AR_CODE_MAX 220
#define AR_DATA_MAX 2048
#define AR_LOOP_MAX 1000
#define AR_BUDGET 100000
typedef struct { u8 type; u32 left, right, data_at, data_size; } ARCode;
typedef struct { u32 bits; bool is_float; } ARReg;
typedef struct {
    ARTarget target;
    ARCode code[AR_CODE_MAX]; size_t count;
    u32 data[AR_DATA_MAX]; size_t data_count;
    u32 offset[2], storage[2]; ARReg data_reg[2];
    u32 active_offset, active_data, active_storage;
    u32 budget, executed;
    bool float_mode;
    bool stop;
    u32 condition_mode;
    u32 last_index, last_address;
    u8 last_type;
} ARContext;

static int parse_hex8(const u8 *s, u32 *out) {
    u32 v = 0;
    for (int i = 0; i < 8; ++i) {
        u8 c = s[i]; u32 d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return -1;
        v = (v << 4) | d;
    }
    *out = v; return 0;
}

static bool parse_code_line(const u8 *s, size_t n, u32 *left, u32 *right) {
    while (n && (*s == ' ' || *s == '\t')) { ++s; --n; }
    if (n < 17 || (s[8] != ' ' && s[8] != '\t')) return false;
    return parse_hex8(s, left) == 0 && parse_hex8(s + 9, right) == 0;
}

static bool code_has_data(const ARCode *c) {
    return c->type == 0xE0 || c->type == 0xFD || c->type == 0xFE ||
           (c->type == 0xF0 && c->left == 0x00F00000);
}

static bool parse_program(ARContext *ctx, const u8 *text, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && text[end] != '\n') ++end;
        size_t n = end - pos;
        u32 raw, right;
        bool is_code = parse_code_line(text + pos, n, &raw, &right);
        if (is_code) {
            if (ctx->count >= AR_CODE_MAX) return false;
            ARCode *c = &ctx->code[ctx->count++];
            c->right = right;
            c->type = (u8)(raw >> 24);
            if ((c->type >> 4) == 0xC || (c->type >> 4) == 0xD || (c->type >> 4) == 0xF)
                c->left = raw & 0x00FFFFFF;
            else { c->type &= 0xF0; c->left = raw & 0x0FFFFFFF; }
            if (code_has_data(c)) {
                u32 bytes = c->type == 0xFE ? c->left : c->right;
                if (bytes > AR_DATA_MAX * sizeof(u32)) return false;
                u32 pairs = (bytes + 7) / 8;
                c->data_at = (u32)ctx->data_count;
                c->data_size = pairs * 2;
                if (ctx->data_count + c->data_size > AR_DATA_MAX) return false;
                for (u32 i = 0; i < pairs; ++i) {
                    pos = end < len ? end + 1 : len;
                    if (pos >= len) return false;
                    end = pos; while (end < len && text[end] != '\n') ++end;
                    n = end - pos;
                    if (!parse_code_line(text + pos, n, &ctx->data[ctx->data_count],
                                         &ctx->data[ctx->data_count + 1])) return false;
                    ctx->data_count += 2;
                }
            }
        }
        pos = end < len ? end + 1 : len;
    }
    return ctx->count != 0;
}

static bool read_width(ARContext *ctx, u32 address, u32 width, u32 *value) {
    u8 bytes[4] = {0};
    if (!ar_mem_read(&ctx->target, address, bytes, width)) return false;
    *value = bytes[0] | ((u32)bytes[1] << 8) | ((u32)bytes[2] << 16) | ((u32)bytes[3] << 24);
    return true;
}
static bool write_width(ARContext *ctx, u32 address, u32 width, u32 value) {
    u8 bytes[4];
    for (u32 i = 0; i < width; ++i) bytes[i] = (u8)(value >> (8 * i));
    return ar_mem_write(&ctx->target, address, bytes, width);
}

static bool condition(ARContext *ctx, const ARCode *c, bool *pass) {
    u32 width = (c->type >= 0x70 && c->type <= 0xA0) ? 2 : 4;
    u32 mem = 0;
    if (ctx->condition_mode == 0 || ctx->condition_mode == 1) {
        if (!read_width(ctx, c->left + ctx->offset[ctx->active_offset], width, &mem)) return false;
    }
    u32 lhs, rhs;
    switch (ctx->condition_mode) {
    case 0: lhs = c->right; rhs = mem; break;
    case 1: lhs = ctx->data_reg[ctx->active_data].bits; rhs = mem; break;
    case 2: lhs = c->right; rhs = ctx->data_reg[ctx->active_data].bits; break;
    case 3: lhs = c->right; rhs = ctx->storage[ctx->active_storage]; break;
    case 4: lhs = ctx->data_reg[ctx->active_data].bits; rhs = ctx->storage[ctx->active_storage]; break;
    default: return false;
    }
    if (width == 2) {
        u32 mask = 0xFFFFu & ~(c->right >> 16);
        lhs &= 0xFFFF;
        rhs &= 0xFFFF;
        /* CTRPF masks the compared value for immediate-vs-value and
           immediate/data-vs-data/storage modes, as appropriate. */
        if (ctx->condition_mode == 0 || ctx->condition_mode == 1 ||
            ctx->condition_mode == 2 || ctx->condition_mode == 3)
            rhs &= mask;
    }
    if (width == 4 && (ctx->condition_mode == 1 || ctx->condition_mode == 2 ||
                       ctx->condition_mode == 4) && ctx->data_reg[ctx->active_data].is_float) {
        float a, b;
        if (ctx->condition_mode == 1) {
            memcpy(&a, &ctx->data_reg[ctx->active_data].bits, sizeof(a));
            memcpy(&b, &mem, sizeof(b));
        } else if (ctx->condition_mode == 2) {
            memcpy(&a, &c->right, sizeof(a));
            memcpy(&b, &ctx->data_reg[ctx->active_data].bits, sizeof(b));
        } else {
            memcpy(&a, &ctx->data_reg[ctx->active_data].bits, sizeof(a));
            b = (float)ctx->storage[ctx->active_storage];
        }
        switch (c->type) {
        case 0x30: case 0x70: *pass = a > b; break;
        case 0x40: case 0x80: *pass = a < b; break;
        case 0x50: case 0x90: *pass = isfinite(a) && isfinite(b) && fabsf(a - b) <= 1.1920929e-7f * fmaxf(fabsf(a), fabsf(b)); break;
        case 0x60: case 0xA0: *pass = !(isfinite(a) && isfinite(b) && fabsf(a - b) <= 1.1920929e-7f * fmaxf(fabsf(a), fabsf(b))); break;
        default: return false;
        }
        return true;
    }
    switch (c->type) {
    case 0x30: case 0x70: *pass = lhs > rhs; break;
    case 0x40: case 0x80: *pass = lhs < rhs; break;
    case 0x50: case 0x90: *pass = lhs == rhs; break;
    case 0x60: case 0xA0: *pass = lhs != rhs; break;
    default: return false;
    }
    return true;
}

static bool run_range(ARContext *ctx, size_t begin, size_t end, u32 depth, bool *break_loop);
static size_t matching_loop(const ARContext *ctx, size_t at, size_t end) {
    u32 nest = 1;
    for (size_t i = at + 1; i < end; ++i) {
        if (ctx->code[i].type >= 0xC0 && ctx->code[i].type <= 0xC2) ++nest;
        else if (ctx->code[i].type == 0xD1 && --nest == 0) return i;
    }
    return end;
}
static size_t skip_condition(const ARContext *ctx, size_t at, size_t end) {
    u32 nest = 1;
    for (size_t i = at + 1; i < end; ++i) {
        u8 t = ctx->code[i].type;
        if ((t >= 0x30 && t <= 0xA0) || t == 0xDD || t == 0xDE || t == 0xFE) ++nest;
        else if (t == 0xD0 && ctx->code[i].right == 0 && --nest == 0) return i;
        else if (t == 0xD2 && ctx->code[i].right == 0) return i;
    }
    return end;
}

static bool run_range(ARContext *ctx, size_t begin, size_t end, u32 depth, bool *break_loop) {
    if (depth > 16) return false;
    for (size_t i = begin; i < end; ++i) {
        if (ctx->stop) return true;
        if (++ctx->budget > AR_BUDGET) return false;
        const ARCode *c = &ctx->code[i];
        ctx->last_index = (u32)i;
        ctx->last_type = c->type;
        ARReg *data = &ctx->data_reg[ctx->active_data];
        u32 addr = c->left + ctx->offset[ctx->active_offset], v = 0;
        ctx->last_address = addr;
        bool pass = true;
        if (c->type >= 0x30 && c->type <= 0xA0) {
            if (!condition(ctx, c, &pass)) return false;
            if (!pass) { i = skip_condition(ctx, i, end); continue; }
            ++ctx->executed; continue;
        }
        switch (c->type) {
        case 0x00: if (!write_width(ctx, addr, 4, c->right)) return false; break;
        case 0x10: if (!write_width(ctx, addr, 2, c->right)) return false; break;
        case 0x20: if (!write_width(ctx, addr, 1, c->right)) return false; break;
        case 0xB0: if (!read_width(ctx, addr, 4, &ctx->offset[ctx->active_offset])) return false; break;
        case 0xC0: case 0xC1: case 0xC2: {
            size_t stop = matching_loop(ctx, i, end);
            if (stop == end) return false;
            u32 count = c->type == 0xC0 ? c->right : ctx->data_reg[c->type - 0xC1].bits;
            if (count > AR_LOOP_MAX) return false;
            for (u32 k = 0; k < count; ++k) {
                bool br = false;
                if (!run_range(ctx, i + 1, stop, depth + 1, &br)) return false;
                if (br) break;
            }
            i = stop; break;
        }
        case 0xD0: if (c->right == 1) { *break_loop = true; return true; } break;
        case 0xD1: break;
        case 0xD2:
            if (c->right) { ctx->stop = true; return true; }
            ctx->offset[ctx->active_offset] = 0;
            memset(&ctx->data_reg[ctx->active_data], 0, sizeof(ARReg));
            break;
        case 0xD3: ctx->offset[c->left & 1] = c->right; break;
        case 0xD4: {
            u32 mode = c->left & 3;
            if (mode > 2) return false;
            ARReg *dst = mode ? &ctx->data_reg[mode-1] : data;
            ARReg *src = mode ? &ctx->data_reg[!(mode-1)] : NULL;
            if (dst->is_float) {
                float a, b;
                memcpy(&a, &dst->bits, sizeof(a));
                memcpy(&b, &c->right, sizeof(b));
                if (src) { float other; memcpy(&other, &src->bits, sizeof(other)); b += other; }
                a += b;
                memcpy(&dst->bits, &a, sizeof(a));
            } else {
                dst->bits += c->right;
                if (src) dst->bits += src->bits;
            }
            break;
        }
        case 0xD5:
            if (!c->left) data->bits = c->right;
            else ctx->data_reg[(c->left-1)&1].bits = c->right;
            break;
        case 0xD6: case 0xD7: case 0xD8: {
            u32 width = c->type == 0xD6 ? 4 : c->type == 0xD7 ? 2 : 1;
            u32 source = c->left ? ctx->data_reg[(c->left-1)&1].bits : data->bits;
            if (!write_width(ctx, c->right + ctx->offset[ctx->active_offset], width, source)) return false;
            ctx->offset[ctx->active_offset] += width; break;
        }
        case 0xD9: case 0xDA: case 0xDB: {
            u32 width = c->type == 0xD9 ? 4 : c->type == 0xDA ? 2 : 1;
            if (!read_width(ctx, c->right + ctx->offset[ctx->active_offset], width, &v)) return false;
            (c->left ? &ctx->data_reg[(c->left-1)&1] : data)->bits = v; break;
        }
        case 0xDC: ctx->offset[ctx->active_offset] += c->right; break;
        case 0xDD:
            if (!(hidKeysDown() & c->right)) i = skip_condition(ctx, i, end);
            break;
        case 0xDE: {
            touchPosition touch = {0}; hidTouchRead(&touch);
            u32 coord = c->left ? touch.py : touch.px;
            bool hit = (hidKeysHeld() & KEY_TOUCH) && coord >= (c->right >> 16) && coord <= (c->right & 0xFFFF);
            if (!hit) i = skip_condition(ctx, i, end);
            break;
        }
        case 0xDF: {
            u16 op = c->right >> 16, p = c->right & 0xFFFF;
            if (c->left == 0x00FFFFFE) {
                bool want_float = (c->right & 1) != 0;
                if (want_float && (c->right & 0x10) && !data->is_float) {
                    float converted = (float)data->bits;
                    memcpy(&data->bits, &converted, sizeof(converted));
                } else if (!want_float && (c->right & 0x10) && data->is_float) {
                    float value;
                    memcpy(&value, &data->bits, sizeof(value));
                    data->bits = (u32)value;
                }
                data->is_float = want_float;
                break;
            }
            if (c->left == 0x00FFFFFF) { ctx->condition_mode = p & 7; break; }
            if (op == 0) {
                if (c->left == 0 && p < 2) ctx->active_offset = p;
                else if (c->left == 1 && p < 2) ctx->active_data = p;
                else if (c->left == 2 && p < 2) ctx->active_storage = p;
            } else if (op == 1) {
                if (p < 2 && c->left == 0) ctx->offset[!p] = ctx->offset[p];
                else if (p < 2 && c->left == 1) ctx->data_reg[!p] = ctx->data_reg[p];
                else if (p < 2 && c->left == 2) ctx->data_reg[p].bits = ctx->storage[p];
            } else if (op == 2) {
                if (p < 2 && c->left == 0) ctx->data_reg[p].bits = ctx->offset[p];
                else if (p < 2 && c->left == 1) ctx->offset[p] = ctx->data_reg[p].bits;
                else if (p < 2 && c->left == 2) ctx->storage[p] = ctx->data_reg[p].bits;
            }
            break;
        }
        case 0xE0: {
            u32 bytes = c->right;
            if (bytes > c->data_size * 4 || !ar_mem_write(&ctx->target, addr, &ctx->data[c->data_at], bytes)) return false;
            break;
        }
        case 0xF0:
            if (c->left == 1) ctx->float_mode = c->right & 1;
            else if (c->left == 0xF00000) return false; /* excluded: in-process ARM routine */
            break;
        case 0xF1: case 0xF2: case 0xF3: {
            if (!read_width(ctx, addr, 4, &v)) return false;
            if (ctx->float_mode) {
                float a, b; memcpy(&a, &v, 4); memcpy(&b, &c->right, 4);
                if (c->type == 0xF1) a += b; else if (c->type == 0xF2) a *= b; else if (b != 0) a /= b;
                memcpy(&v, &a, 4);
            } else if (c->type == 0xF1) v += c->right;
            else if (c->type == 0xF2) v *= c->right;
            else if (c->right) v /= c->right;
            if (!write_width(ctx, addr, 4, v)) return false;
            break;
        }
        case 0xF4: case 0xF5:
            if (data->is_float) {
                float a, b; memcpy(&a, &data->bits, 4); memcpy(&b, &c->right, 4);
                if (c->type == 0xF4) a *= b; else if (b != 0) a /= b;
                memcpy(&data->bits, &a, 4);
            } else if (c->type == 0xF4) data->bits *= c->right;
            else if (c->right) data->bits /= c->right;
            break;
        case 0xF6: data->bits &= c->right; break;
        case 0xF7: data->bits |= c->right; break;
        case 0xF8: data->bits ^= c->right; break;
        case 0xF9: data->bits = ~data->bits; break;
        case 0xFA: data->bits <<= c->right; break;
        case 0xFB: data->bits >>= c->right; break;
        case 0xFC:
            if (ctx->offset[0] && ctx->offset[1] &&
                !ar_mem_copy(&ctx->target, ctx->offset[0], ctx->offset[1], c->right)) return false;
            break;
        case 0xFD: return false; /* persistent code hook requires an in-process executor */
        case 0xFE: {
            u32 bytes = c->left, found;
            if (!bytes || bytes > c->data_size * 4 || !c->right) break;
            if (!ar_mem_search(&ctx->target, ctx->offset[ctx->active_offset], c->right,
                               (const u8 *)&ctx->data[c->data_at], bytes, &found)) {
                i = skip_condition(ctx, i, end); break;
            }
            ctx->offset[ctx->active_offset] = found; break;
        }
        case 0xFF:
            if (c->right < c->left) return false;
            v = c->left + (u32)(svcGetSystemTick() % ((u64)c->right - c->left + 1));
            if (data->is_float) { float f = (float)v; memcpy(&data->bits, &f, sizeof(f)); }
            else data->bits = v;
            break;
        default: return false;
        }
        ++ctx->executed;
        if (ctx->stop) return true;
    }
    return true;
}

int ar_execute_request(const u8 *request, size_t request_len, u8 *reply, size_t cap, size_t *reply_len) {
    size_t sep = 0;
    while (sep < request_len && request[sep] != '\n') ++sep;
    if (sep != 16 || sep == request_len) {
        int n = snprintf((char *)reply, cap, "error=expected 16-digit title ID and AR text");
        if (n < 0 || (size_t)n >= cap) return -1;
        *reply_len = (size_t)n; return 0;
    }
    u64 title_id = 0;
    for (size_t i = 0; i < sep; ++i) {
        u8 c = request[i], d;
        if (c >= '0' && c <= '9') d = c-'0';
        else if (c >= 'a' && c <= 'f') d = c-'a'+10;
        else if (c >= 'A' && c <= 'F') d = c-'A'+10;
        else {
            int n = snprintf((char *)reply, cap, "error=title ID is not hexadecimal");
            if (n < 0 || (size_t)n >= cap) return -1;
            *reply_len = (size_t)n; return 0;
        }
        title_id = (title_id << 4) | d;
    }
    static ARContext ctx;
    static u32 persistent_storage[2];
    memset(&ctx, 0, sizeof(ctx));
    ctx.storage[0] = persistent_storage[0];
    ctx.storage[1] = persistent_storage[1];
    if (!parse_program(&ctx, request + sep + 1, request_len - sep - 1)) {
        int n = snprintf((char *)reply, cap, "error=invalid AR text or unsupported data block");
        if (n < 0 || (size_t)n >= cap) return -1;
        *reply_len = (size_t)n; return 0;
    }
    if (!ar_target_open(&ctx.target, title_id)) {
        int n = snprintf((char *)reply, cap, "error=title %016llX is not running",
                         (unsigned long long)title_id);
        if (n < 0 || (size_t)n >= cap) return -1;
        *reply_len = (size_t)n; return 0;
    }
    bool uses_hid = false;
    for (size_t i = 0; i < ctx.count; ++i)
        if (ctx.code[i].type == 0xDD || ctx.code[i].type == 0xDE) uses_hid = true;
    if (uses_hid) {
        Result hid_rc = hidInit();
        if (R_FAILED(hid_rc)) {
            ar_target_close(&ctx.target);
            int n = snprintf((char *)reply, cap, "error=HID init failed: 0x%08lX", (unsigned long)hid_rc);
            if (n < 0 || (size_t)n >= cap) return -1;
            *reply_len = (size_t)n; return 0;
        }
        hidScanInput();
    }
    bool br = false;
    bool ok = run_range(&ctx, 0, ctx.count, 0, &br);
    persistent_storage[0] = ctx.storage[0];
    persistent_storage[1] = ctx.storage[1];
    if (uses_hid) hidExit();
    ar_target_close(&ctx.target);
    if (!ok) {
        int n = snprintf((char *)reply, cap,
                         "error=execution failed at line %lu type %02X address %08lX",
                         (unsigned long)(ctx.last_index + 1), ctx.last_type,
                         (unsigned long)ctx.last_address);
        if (n < 0 || (size_t)n >= cap) return -1;
        *reply_len = (size_t)n; return 0;
    }
    int n = snprintf((char *)reply, cap, "executed=%lu", (unsigned long)ctx.executed);
    if (n < 0 || (size_t)n >= cap) return -1;
    *reply_len = (size_t)n; return 0;
}
