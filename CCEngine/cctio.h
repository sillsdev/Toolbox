#if !defined(_CCTIO_H)
#define _CCTIO_H
#include <stdio.h>

#define BUFFERSIZE 2048
#define UNGETBUFFERSIZE 100

typedef struct
{
    char Buffer[BUFFERSIZE + UNGETBUFFERSIZE];
    unsigned iBufferFront;
    unsigned iBufferEnd;
    BOOL fEndOfFile;
    FILE *hfFile;
    BOOL fTextMode;
    BOOL fWrite;
} WFILE;

WFILE * wfopen(char * pszCCTFile, char * mode);
int wfclose(WFILE * stream);
int wfeof(WFILE * stream);
int wgetc(WFILE * stream);
int wungetc(int ch, WFILE * stream);
int wfputc(int ch, WFILE * stream);
int wfflush(WFILE * stream);
#endif
