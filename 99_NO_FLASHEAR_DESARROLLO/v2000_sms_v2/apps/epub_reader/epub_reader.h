#ifndef EPUB_READER_H
#define EPUB_READER_H

#include "v2000_sdk.h"

#define WIN_EPUB_READER_MAIN 0x003E0130u

void epub_reader_open(void);
void epub_reader_menu_entry(uint32 p1, uint32 p2);

#endif /* EPUB_READER_H */
