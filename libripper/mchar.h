#ifndef __MCHAR_H__
#define __MCHAR_H__

#include "srtypes.h"

char *subnstr_until(const char *str, char *until, char *newstr, int maxlen);
char *left_str(char *str, int len);
char *format_byte_size(char *str, long size);
void trim(char *str);
void sr_strncpy(char* dst, char* src, int n);

void sr_set_locale (void);

int utf8_copy (gchar* dst, const gchar* src, int dst_size);
int id3_string_from_utf8 (char* c, int clen, const gchar* m);
int id3v1_string_from_utf8 (char* dst, int dst_size, const gchar* src);
int id3v1_field_from_utf8 (char* dst, int dst_size, const gchar* src);

#endif /*__MCHAR_H__*/
