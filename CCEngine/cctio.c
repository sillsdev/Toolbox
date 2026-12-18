/* Buffered CC file I/O. The stream handles line endings itself so
   that the Windows CRT never translates CRLF or treats Ctrl-Z as EOF. */
#if defined(UNIX)
#include "wtype.h"
#else
#include <windows.h>
#include <share.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cc.h"
#include "cctio.h"

void CloseFile(WFILE * stream)
{
    fclose(stream->hfFile);
}

WFILE * wfopen(char * pszFileName, char * mode)
{
    FILE *file;
    WFILE *stream;
#if defined(UNIX)
    file = fopen(pszFileName, mode);
#else
    wchar_t path[MAX_PATH];
    const wchar_t *binaryMode;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, pszFileName, -1, path, MAX_PATH))
        return NULL;

    switch (mode[0])
    {
    case 'r': binaryMode = L"rb"; break;
    case 'w': binaryMode = L"wb"; break;
    case 'a': binaryMode = L"ab"; break;
    default: return NULL;
    }
    file = _wfsopen(path, binaryMode, mode[0] == 'r' ? _SH_DENYNO : _SH_DENYWR);
#endif
    if (!file)
        return NULL;

    stream = malloc(sizeof(WFILE));
    if (!stream)
    {
        fclose(file);
        return NULL;
    }
    stream->hfFile = file;
    stream->iBufferFront = stream->iBufferEnd = UNGETBUFFERSIZE;
    stream->fEndOfFile = FALSE;
    stream->fTextMode = strchr(mode, 'b') == NULL;
    stream->fWrite = mode[0] != 'r';
    return stream;
}

int wfflush(WFILE * stream)
{
    if (stream->fWrite)
    {
        size_t count = stream->iBufferEnd - UNGETBUFFERSIZE;
        if (fwrite(stream->Buffer + UNGETBUFFERSIZE, 1, count, stream->hfFile) != count)
            return EOF;
        if (fflush(stream->hfFile) != 0)
            return EOF;
    }
    stream->iBufferFront = stream->iBufferEnd = UNGETBUFFERSIZE;
    return 0;
}

int wfclose(WFILE * stream)
{
    // A failed block write must not be retried on close. A short read
    // caused by an I/O error must not be reported as a normal EOF.
    int result = ferror(stream->hfFile) ? EOF : wfflush(stream);
    if (fclose(stream->hfFile) != 0)
        result = EOF;
    free(stream);
    return result;
}

BOOL wfeof(WFILE * stream)
{
    if (stream)
        return stream->fEndOfFile;
    else
    {
        if (!lpszCCTableBuffer)
            return TRUE;
        else
            return *lpszCCTableBuffer == 0;
    }
}

int wgetc(WFILE * stream)
{
    int ch;

    if (!stream)
    {
        if (!lpszCCTableBuffer || !*lpszCCTableBuffer)
            return EOF;
        else
            return (*lpszCCTableBuffer++) & 0xFF;
    }

    if (stream->fEndOfFile)
        return EOF;

    else if (stream->iBufferFront == stream->iBufferEnd)
    {
        stream->iBufferFront= UNGETBUFFERSIZE;

        stream->iBufferEnd = fread(stream->Buffer + UNGETBUFFERSIZE, 1, BUFFERSIZE, stream->hfFile)
            + UNGETBUFFERSIZE;
        if (stream->iBufferEnd == UNGETBUFFERSIZE)
        {
            stream->fEndOfFile= TRUE;
            return EOF;
        }
    }

    ch= stream->Buffer[(stream->iBufferFront)] & 0xFF;

    (stream->iBufferFront)++;

    /* if text mode ignore CR */
    if (stream->fTextMode && ch == '\r')
        return wgetc(stream);
    else
        return ch;
}

int wungetc(int ch, WFILE * stream)
{
    if (!stream)
    {
        if (!lpszCCTableBuffer)
            return EOF;
        else
        {
            *--lpszCCTableBuffer= ch;

            return ch;
        }
    }

    if (stream->iBufferFront == 0)
        return EOF;

    stream->Buffer[--(stream->iBufferFront)]= ch;

    return ch;
}

int wfputc(int ch, WFILE * stream)
{
#if !defined(UNIX)
    if (stream->fTextMode && ch == '\n')
        if (wfputc('\r', stream) == EOF)
            return EOF;
#endif
		
    if (stream->iBufferEnd == BUFFERSIZE + UNGETBUFFERSIZE)
    {
        if (fwrite(stream->Buffer + UNGETBUFFERSIZE, 1, BUFFERSIZE, stream->hfFile) != BUFFERSIZE)
            return EOF;
        stream->iBufferEnd= UNGETBUFFERSIZE;
    }
    stream->Buffer[stream->iBufferEnd]= ch;
    (stream->iBufferEnd)++;

    return (unsigned char)ch;
}
