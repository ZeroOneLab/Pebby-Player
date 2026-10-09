#ifndef URL_ENCODE_H
#define URL_ENCODE_H

/**
 * @file    url_encode.h
 * @brief   通用 URL 百分号编码（RFC 3986 / application/x-www-form-urlencoded）
 *
 * 对以下字符进行编码：
 *   +  空格  /   ?   %   #   &   =
 *  → %2B %20 %2F %3F %25 %23 %26 %3D
 *
 * 使用方式：
 *   char encoded[256];
 *   int len = url_encode("products/123/dev", encoded, sizeof(encoded));
 *   if (len < 0) { // buffer too small }
 *   // encoded = "products%2F123%2Fdev"
 *
 * @note    不支持原地编码（输出 ≥ 输入长度）
 * @note    目标缓冲区建议大小为 源长度 × 3（最坏情况每个字符都编码）
 */

/**
 * @brief   对字符串进行 URL 百分号编码
 * @param   [in]  src:      源字符串
 * @param   [out] dst:      目标缓冲区
 * @param   [in]  dst_size: 目标缓冲区大小（字节，含 '\0'）
 * @retval  >=0: 编码后字符串长度（不含 '\0'）
 * @retval  -1:  参数无效或目标缓冲区不足
 */
int url_encode(const char *src, char *dst, int dst_size);

#endif /* URL_ENCODE_H */
