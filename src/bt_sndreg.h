/* bt_sndreg.h -- see bt_sndreg.c. Task level. Returns the BTSoundLink, or NULL. */
#ifndef OS9BT_SNDREG_H
#define OS9BT_SNDREG_H

void *BT_SoundRegister(void);

/* Selects the output when headphones connect, and at startup if it was selected last time. */
void BT_SoundServiceAtTask(void);

#endif
