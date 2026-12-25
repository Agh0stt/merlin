#include "sha256.h"

typedef struct merlin_sha256_context {
    unsigned int state[8];
    unsigned int total_low;
    unsigned int total_high;
    unsigned int used;
    unsigned char block[64];
} merlin_sha256_context;

static const unsigned int merlin_sha256_k[64] = {
    0x428A2F98u,0x71374491u,0xB5C0FBCFu,0xE9B5DBA5u,0x3956C25Bu,0x59F111F1u,0x923F82A4u,0xAB1C5ED5u,
    0xD807AA98u,0x12835B01u,0x243185BEu,0x550C7DC3u,0x72BE5D74u,0x80DEB1FEu,0x9BDC06A7u,0xC19BF174u,
    0xE49B69C1u,0xEFBE4786u,0x0FC19DC6u,0x240CA1CCu,0x2DE92C6Fu,0x4A7484AAu,0x5CB0A9DCu,0x76F988DAu,
    0x983E5152u,0xA831C66Du,0xB00327C8u,0xBF597FC7u,0xC6E00BF3u,0xD5A79147u,0x06CA6351u,0x14292967u,
    0x27B70A85u,0x2E1B2138u,0x4D2C6DFCu,0x53380D13u,0x650A7354u,0x766A0ABBu,0x81C2C92Eu,0x92722C85u,
    0xA2BFE8A1u,0xA81A664Bu,0xC24B8B70u,0xC76C51A3u,0xD192E819u,0xD6990624u,0xF40E3585u,0x106AA070u,
    0x19A4C116u,0x1E376C08u,0x2748774Cu,0x34B0BCB5u,0x391C0CB3u,0x4ED8AA4Au,0x5B9CCA4Fu,0x682E6FF3u,
    0x748F82EEu,0x78A5636Fu,0x84C87814u,0x8CC70208u,0x90BEFFFAu,0xA4506CEBu,0xBEF9A3F7u,0xC67178F2u
};

static unsigned int sha_rotr(unsigned int value, unsigned int bits)
{
    return (value >> bits) | (value << (32u - bits));
}

static unsigned int sha_load_be(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
        ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static void sha_store_be(unsigned char *p, unsigned int value)
{
    p[0] = (unsigned char)(value >> 24);
    p[1] = (unsigned char)(value >> 16);
    p[2] = (unsigned char)(value >> 8);
    p[3] = (unsigned char)value;
}

static void sha_transform(merlin_sha256_context *ctx, const unsigned char block[64])
{
    unsigned int w[64];
    unsigned int a,b,c,d,e,f,g,h,i;
    for (i = 0; i < 16; i++) { w[i] = sha_load_be(block + i * 4u); }
    for (i = 16; i < 64; i++) {
        unsigned int x = w[i - 15];
        unsigned int y = w[i - 2];
        unsigned int s0 = sha_rotr(x, 7) ^ sha_rotr(x, 18) ^ (x >> 3);
        unsigned int s1 = sha_rotr(y, 17) ^ sha_rotr(y, 19) ^ (y >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a=ctx->state[0]; b=ctx->state[1]; c=ctx->state[2]; d=ctx->state[3];
    e=ctx->state[4]; f=ctx->state[5]; g=ctx->state[6]; h=ctx->state[7];
    for (i = 0; i < 64; i++) {
        unsigned int s1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
        unsigned int choice = (e & f) ^ (~e & g);
        unsigned int t1 = h + s1 + choice + merlin_sha256_k[i] + w[i];
        unsigned int s0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
        unsigned int majority = (a & b) ^ (a & c) ^ (b & c);
        unsigned int t2 = s0 + majority;
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c; ctx->state[3]+=d;
    ctx->state[4]+=e; ctx->state[5]+=f; ctx->state[6]+=g; ctx->state[7]+=h;
}

static void sha_init(merlin_sha256_context *ctx)
{
    static const unsigned int initial[8] = {
        0x6A09E667u,0xBB67AE85u,0x3C6EF372u,0xA54FF53Au,
        0x510E527Fu,0x9B05688Cu,0x1F83D9ABu,0x5BE0CD19u
    };
    unsigned int i;
    for (i = 0; i < 8; i++) { ctx->state[i] = initial[i]; }
    ctx->total_low = 0;
    ctx->total_high = 0;
    ctx->used = 0;
}

static void sha_update(merlin_sha256_context *ctx, const unsigned char *data,
    unsigned int length)
{
    unsigned int old = ctx->total_low;
    ctx->total_low += length;
    if (ctx->total_low < old) { ctx->total_high++; }
    while (length > 0) {
        unsigned int take = 64u - ctx->used;
        unsigned int i;
        if (take > length) { take = length; }
        for (i = 0; i < take; i++) { ctx->block[ctx->used + i] = data[i]; }
        ctx->used += take;
        data += take;
        length -= take;
        if (ctx->used == 64u) {
            sha_transform(ctx, ctx->block);
            ctx->used = 0;
        }
    }
}

void merlin_sha256_hex(const void *data, unsigned int length, char output[65])
{
    static const char digits[] = "0123456789abcdef";
    merlin_sha256_context ctx;
    unsigned char padding[64];
    unsigned char digest[32];
    unsigned int bit_low;
    unsigned int bit_high;
    unsigned int pad_length;
    unsigned int i;
    sha_init(&ctx);
    sha_update(&ctx, (const unsigned char *)data, length);
    bit_low = ctx.total_low << 3;
    bit_high = (ctx.total_high << 3) | (ctx.total_low >> 29);
    padding[0] = 0x80;
    for (i = 1; i < 64; i++) { padding[i] = 0; }
    pad_length = ctx.used < 56u ? 56u - ctx.used : 120u - ctx.used;
    sha_update(&ctx, padding, pad_length);
    sha_store_be(ctx.block + 56, bit_high);
    sha_store_be(ctx.block + 60, bit_low);
    sha_transform(&ctx, ctx.block);
    for (i = 0; i < 8; i++) { sha_store_be(digest + i * 4u, ctx.state[i]); }
    for (i = 0; i < 32; i++) {
        output[i * 2u] = digits[digest[i] >> 4];
        output[i * 2u + 1u] = digits[digest[i] & 15u];
    }
    output[64] = '\0';
}
