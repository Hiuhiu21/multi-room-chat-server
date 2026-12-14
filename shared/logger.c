#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include "logger.h"

static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

static void write_log(FILE *stream, const char *level, const char *format, va_list args)
{
    time_t now = time(NULL);
    struct tm time_info;

    pthread_mutex_lock(&log_mutex);

    if (localtime_r(&now, &time_info) != NULL)
    {
        fprintf(stream, "[%02d:%02d:%02d] ",
                time_info.tm_hour,
                time_info.tm_min,
                time_info.tm_sec);
    }

    fprintf(stream, "[%s] ", level);
    vfprintf(stream, format, args);
    fprintf(stream, "\n");
    fflush(stream);

    pthread_mutex_unlock(&log_mutex);
}

void log_info(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    write_log(stdout, "INFO", format, args);
    va_end(args);
}

void log_error(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    write_log(stderr, "ERROR", format, args);
    va_end(args);
}
