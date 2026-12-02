/* Force-included when compiling kernel/lib/string.c for host tests. */
#define memcpy  xn_memcpy
#define memmove xn_memmove
#define memset  xn_memset
#define memcmp  xn_memcmp
#define strlen  xn_strlen
#define strnlen xn_strnlen
#define strcmp  xn_strcmp
#define strncmp xn_strncmp
