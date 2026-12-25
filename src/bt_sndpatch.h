/*
 * bt_sndpatch.h -- what the Sound control panel shows while the headphones are away.
 *
 * The output stays "Bluetooth Audio" then, so that every program follows the headphones when
 * they return, but the sound comes from the speakers, and the panel should say so. It asks
 * GetDefaultSoundOutput, which is _SoundDispatch with 0x021C0018 in D0: this patch lets the
 * Sound Manager answer, and then puts the speakers in place of our output if `present` is 0.
 * Every other call goes straight on.
 *
 * Only in the Sound control panel, though: the Sound Manager asks itself the same question
 * through the same trap when a program opens a sound, and must get the truth. A patch made
 * while a program runs counts for that program alone, so sound/bt_sound.c makes it when the
 * panel asks our output about itself, which it does before it marks the list.
 *
 * 68K code, as the trap may be called from either side. tests/test_sndpatch.py runs it.
 */
#ifndef OS9BT_SNDPATCH_H
#define OS9BT_SNDPATCH_H

#define BT_SND_TRAP  0xA800
#define BT_SND_GET   0x021C0018UL           /* OSErr GetDefaultSoundOutput(Component *) */
#define BT_SND_SET   0x02200018UL           /* OSErr SetDefaultSoundOutput(Component) */

#define BT_PATCH_WORDS 37
/* the word offsets of the addresses to fill in */
enum { kPatOrig1 = 5, kPatOrig2 = 11, kPatAsked = 16, kPatShownFor = 21, kPatPresent = 26,
       kPatSpeaker = 30 };
static const unsigned short kSndPatch[BT_PATCH_WORDS] = {
    0x0C80, 0x021C, 0x0018,                 /*      cmpi.l  #BT_SND_GET,d0        */
    0x6706,                                 /*      beq.s   get                   */
    0x4EF9, 0, 0,                           /*      jmp     original              */
    0x4267,                                 /* get: clr.w   -(sp)                 */
    0x2F2F, 0x0006,                         /*      move.l  6(sp),-(sp)           */
    0x4EB9, 0, 0,                           /*      jsr     original              */
    0x3F5F, 0x0008,                         /*      move.w  (sp)+,8(sp)           */
    0x52B9, 0, 0,                           /*      addq.l  #1,asked              */
    0x206F, 0x0004,                         /*      movea.l 4(sp),a0              */
    0x2239, 0, 0,                           /*      move.l  shownFor,d1           */
    0xB290,                                 /*      cmp.l   (a0),d1               */
    0x6612,                                 /*      bne.s   out                   */
    0x4AB9, 0, 0,                           /*      tst.l   present               */
    0x660A,                                 /*      bne.s   out                   */
    0x2239, 0, 0,                           /*      move.l  speakerDev,d1         */
    0x6702,                                 /*      beq.s   out                   */
    0x2081,                                 /*      move.l  d1,(a0)               */
    0x205F,                                 /* out: movea.l (sp)+,a0              */
    0x588F,                                 /*      addq.l  #4,sp                 */
    0x4ED0                                  /*      jmp     (a0)                  */
};

#endif
