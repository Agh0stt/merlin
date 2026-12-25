#ifndef MERLIN_ABF_H
#define MERLIN_ABF_H

#include <stdint.h>

#define ABF_MAGIC "ABF\0"
#define ABF_MAJOR 1u
#define ABF_MINOR 0u
#define ABF_HEADER_SIZE 16u
#define ABF_DIRECTORY_ENTRY_SIZE 12u
#define ABF_INSN_SIZE 16u
#define ABF_NO_REG UINT16_C(0xffff)
#define ABF_MAX_FILE_SIZE (256u * 1024u * 1024u)
#define ABF_AOT_CACHE_ABI "MerlinOS-ACABFP-native-cache-v2"

/* ABF v1 retains FBC's checked metadata sections and replaces CODE with
 * fixed-size, register-based instructions. Branch targets are instruction
 * indexes relative to the containing function. Registers are 64-bit slots.
 */
enum ABFOpcode {
    ABF_NOP=0x00, ABF_LOAD_CONST=0x01, ABF_LOAD_NULL=0x02, ABF_MOVE=0x03,
    ABF_LOAD_GLOBAL=0x12, ABF_STORE_GLOBAL=0x13,
    ABF_I32_ADD=0x20, ABF_I32_SUB, ABF_I32_MUL, ABF_I32_DIV, ABF_I32_MOD,
    ABF_I32_NEG, ABF_I32_EQ, ABF_I32_NE, ABF_I32_LT, ABF_I32_LE,
    ABF_I32_GT, ABF_I32_GE,
    ABF_I64_ADD=0x30, ABF_I64_SUB, ABF_I64_MUL, ABF_I64_DIV, ABF_I64_MOD,
    ABF_I64_NEG, ABF_I64_EQ, ABF_I64_NE, ABF_I64_LT, ABF_I64_LE,
    ABF_I64_GT, ABF_I64_GE,
    ABF_F32_ADD=0x40, ABF_F32_SUB, ABF_F32_MUL, ABF_F32_DIV, ABF_F32_NEG,
    ABF_F32_EQ, ABF_F32_NE, ABF_F32_LT, ABF_F32_LE, ABF_F32_GT, ABF_F32_GE,
    ABF_F64_ADD=0x50, ABF_F64_SUB, ABF_F64_MUL, ABF_F64_DIV, ABF_F64_NEG,
    ABF_F64_EQ, ABF_F64_NE, ABF_F64_LT, ABF_F64_LE, ABF_F64_GT, ABF_F64_GE,
    ABF_JMP=0x60, ABF_JMP_IF_FALSE, ABF_JMP_IF_TRUE,
    ABF_CALL=0x70, ABF_CALL_IMPORT, ABF_RET, ABF_RET_VOID,
    ABF_I32_TO_I64=0x80, ABF_I64_TO_I32, ABF_F32_TO_F64, ABF_F64_TO_F32,
    ABF_I32_TO_F32, ABF_I32_TO_F64, ABF_F32_TO_I32, ABF_F64_TO_I32,
    ABF_STR_CONCAT=0x90, ABF_STR_EQ, ABF_STR_LEN,
    ABF_NEW_ARRAY=0xa0, ABF_ARRAY_GET, ABF_ARRAY_SET, ABF_ARRAY_LEN,
    ABF_NEW_STRUCT, ABF_FIELD_GET, ABF_FIELD_SET,
    ABF_I32_AND=0xb0, ABF_I32_OR, ABF_I32_XOR, ABF_I32_SHL, ABF_I32_SHR,
    ABF_I64_AND=0xb8, ABF_I64_OR, ABF_I64_XOR, ABF_I64_SHL, ABF_I64_SHR,
    ABF_I64_TO_F32=0xc0, ABF_I64_TO_F64, ABF_F32_TO_I64, ABF_F64_TO_I64,
    ABF_BIT_NOT=0xc4, ABF_TRAP=0xc5, ABF_BOOL_NOT=0xc6, ABF_BOOLIFY=0xc7
};

/* Instruction layout (little-endian):
 *   u8 opcode, u8 flags, u16 dst, u16 a, u16 b, u16 c, u16 aux, u32 imm.
 *   Unary: dst=a. Binary: dst=a, second operand=b. Calls: dst (or NO_REG),
 *   a=first argument register, aux=argument count, imm=function/import id.
 *   Jumps: a=condition register for conditional forms, imm=target instruction.
 *   NEW_ARRAY: dst, a=first element register, aux=count, imm=array type.
 *   ARRAY_GET/SET: a=array, b=index, c=value for SET. FIELD_* use aux=field,
 *   imm=struct type. LOAD_CONST uses imm=constant ID; globals use imm=global ID.
 */

static inline uint16_t abf_rd16(const unsigned char *p)
{ return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8); }
static inline uint32_t abf_rd32(const unsigned char *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline void abf_wr16(unsigned char *p, uint16_t x)
{ p[0]=(unsigned char)x; p[1]=(unsigned char)(x>>8); }
static inline void abf_wr32(unsigned char *p, uint32_t x)
{ p[0]=(unsigned char)x; p[1]=(unsigned char)(x>>8);
  p[2]=(unsigned char)(x>>16); p[3]=(unsigned char)(x>>24); }

#endif
