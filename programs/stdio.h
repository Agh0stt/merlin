#ifndef MERLIN_STDIO_H
#define MERLIN_STDIO_H

#include <stddef.h>
#include <stdarg.h>

typedef struct MerlinFILE FILE;
typedef long fpos_t;

#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

int printf(const char *format, ...);
int vprintf(const char *format, va_list args);
int scanf(const char *format, ...);
int vscanf(const char *format, va_list args);
int fprintf(FILE *stream, const char *format, ...);
int vfprintf(FILE *stream, const char *format, va_list args);
int fscanf(FILE *stream, const char *format, ...);
int vfscanf(FILE *stream, const char *format, va_list args);
int sprintf(char *destination, const char *format, ...);
int snprintf(char *destination, size_t capacity, const char *format, ...);
int vsprintf(char *destination, const char *format, va_list args);
int vsnprintf(char *destination, size_t capacity, const char *format,
    va_list args);
int sscanf(const char *input, const char *format, ...);
int vsscanf(const char *input, const char *format, va_list args);
int puts(const char *text);
int putchar(int ch);
int getchar(void);

FILE *fopen(const char *path, const char *mode);
FILE *freopen(const char *path, const char *mode, FILE *stream);
int fclose(FILE *stream);
int fflush(FILE *stream);
size_t fread(void *buffer, size_t size, size_t count, FILE *stream);
size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream);
int fseek(FILE *stream, long offset, int origin);
long ftell(FILE *stream);
void rewind(FILE *stream);
int fgetpos(FILE *stream, fpos_t *position);
int fsetpos(FILE *stream, const fpos_t *position);
int fgetc(FILE *stream);
int fputc(int ch, FILE *stream);
char *fgets(char *buffer, int capacity, FILE *stream);
int fputs(const char *text, FILE *stream);
int ungetc(int ch, FILE *stream);
int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);
int fileno(FILE *stream);
int setvbuf(FILE *stream, char *buffer, int mode, size_t size);
void setbuf(FILE *stream, char *buffer);
void perror(const char *prefix);
int remove(const char *path);
int rename(const char *old_path, const char *new_path);

#define getc(stream) fgetc(stream)
#define putc(ch, stream) fputc((ch), (stream))

#endif
