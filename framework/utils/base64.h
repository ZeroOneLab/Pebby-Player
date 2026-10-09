/**
 * @file    base64.h
 * @brief   Base64 编解码（libb64 public domain 实现）
 *
 * 底层实现来自 libb64（public domain）：
 *   http://libb64.sourceforge.net/
 *
 * 使用方式：
 *   #include "base64.h"
 *   // 编码与解码 API 分别见 base64_encode_* / base64_decode_* 系列函数
 */

#ifndef BASE64_H
#define BASE64_H

/* ================================================================
 *  编码 API
 * ================================================================ */

typedef enum {
	step_A, step_B, step_C
} base64_encodestep;

typedef struct {
	base64_encodestep step;
	char result;
	int  stepcount;
} base64_encodestate;

void base64_init_encodestate(base64_encodestate *state);
char base64_encode_value(char value_in);
int  base64_encode_block(const char *plaintext_in, int length_in,
                         char *code_out, base64_encodestate *state);
int  base64_encode_blockend(char *code_out, base64_encodestate *state);

/* ================================================================
 *  解码 API
 * ================================================================ */

typedef enum {
	step_a, step_b, step_c, step_d
} base64_decodestep;

typedef struct {
	base64_decodestep step;
	char plainchar;
} base64_decodestate;

void base64_init_decodestate(base64_decodestate *state);
int  base64_decode_value(char value_in);
int  base64_decode_block(const char *code_in, int length_in,
                         char *plaintext_out, base64_decodestate *state);

#endif /* BASE64_H */
