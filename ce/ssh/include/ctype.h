#define isdigit(c) ((unsigned int)((c) - '0') <= 9)
#define isspace(c) ((c) == ' ' || (unsigned int)((c) - '\t') <= 4)
#define isalpha(c) ((unsigned int)(((c) | 32) - 'a') <= 25)
#define isprint(c) ((unsigned int)((c) - ' ') < 95)
