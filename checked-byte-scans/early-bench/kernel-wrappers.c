#include <string.h>

/* These entry points model caller-side bounds contracts for the exact extracts. */
int git_blank_bounded(const char text[static 4096], unsigned length)
{
    if (length > 4096)
        return -1;
    return ws_blank_line(text, (int)length);
}

int git_blank_fixed(const char text[static 4096], unsigned length)
{
    if (length != 4096)
        return -1;
    return ws_blank_line(text, 4096);
}

int git_blank_local(const char *source, unsigned length)
{
    char buffer[4096];
    if (length > sizeof(buffer))
        return -1;
    memcpy(buffer, source, length);
    return ws_blank_line(buffer, (int)length);
}

int jsonb_text_bounded(const unsigned char text[static 4096], unsigned length)
{
    if (length > 4096)
        return -1;
    return (int)check_text(text, 0, 0, length);
}

int jsonb_text_fixed(const unsigned char text[static 4096], unsigned length)
{
    if (length != 4096)
        return -1;
    return (int)check_text(text, 0, 0, 4096);
}

int jsonb_text_generic(const unsigned char *text, unsigned length)
{
    return (int)check_text(text, 0, 0, length);
}

int jsonb_text_local(const unsigned char *source, unsigned length)
{
    unsigned char buffer[4096];
    if (length > sizeof(buffer))
        return -1;
    memcpy(buffer, source, length);
    return (int)check_text(buffer, 0, 0, length);
}

int tar_null_bounded(const char block[static 512], unsigned length)
{
    if (length != 512)
        return -1;
    return archive_block_is_null(block);
}

int tar_null_generic(const char *block, unsigned length)
{
    if (length != 512)
        return -1;
    return archive_block_is_null(block);
}
