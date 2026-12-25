#ifndef MERLIN_STRING_H
#define MERLIN_STRING_H

#include <stddef.h>

void *memcpy(void *destination, const void *source, unsigned int count);
void *memmove(void *destination, const void *source, unsigned int count);
void *memset(void *destination, int value, unsigned int count);
int memcmp(const void *left, const void *right, unsigned int count);
void *memchr(const void *memory, int character, size_t count);
unsigned int strlen(const char *text);
int strcmp(const char *left, const char *right);
char *strcpy(char *destination, const char *source);
char *strncpy(char *destination, const char *source, unsigned int count);
char *strcat(char *destination, const char *source);
char *strncat(char *destination, const char *source, size_t count);
int strncmp(const char *left, const char *right, size_t count);
size_t strnlen(const char *text, size_t maximum);
char *strchr(const char *text, int character);
char *strrchr(const char *text, int character);
char *strstr(const char *text, const char *substring);
size_t strspn(const char *text, const char *accept);
size_t strcspn(const char *text, const char *reject);
char *strpbrk(const char *text, const char *accept);
char *strtok(char *text, const char *delimiters);
char *strtok_r(char *text, const char *delimiters, char **state);
char *strerror(int error_number);

#endif
