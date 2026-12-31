/* Funzioni per la creazione,lettura e gestione
   della memoria della CreatiVision */

#include <stddef.h>
#include "../include/defs.h"

int loadRom(const char *, BYTE *, size_t);

int createCvMemory(BYTE *, const char *, const char *);

bool CvRom_NeedsFourWayJoystick(const BYTE *rom, size_t size);
