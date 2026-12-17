#include <stddef.h>
#include <time.h>
void *ssh_ce_realloc(void *ptr, size_t len);
time_t ssh_ce_time(time_t *now);
int ssh_ce_entropy(void *context, unsigned char *output, size_t size);
extern int ssh_ce_seeded;
void ssh_ce_error_trace(int code, const char *error);
#define realloc ssh_ce_realloc
#define time ssh_ce_time
#define difftime(end, start) ((end) - (start))
