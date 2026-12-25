/* bt_sound.r -- the component's description, laid out by hand: ComponentResource, then
 * ComponentResourceExtension and one ComponentPlatformInfo (Components.h). 'sdev' 'BTsn'. */
data 'thng' (128, "Bluetooth Sound", purgeable) {
    $"73646576" $"4254736E" $"4F533942"     /* type, subtype, manufacturer 'OS9B' */
    $"80000000" $"00000000"                 /* wants the register message; mask */
    $"00000000" $"0000"                     /* no 68K code */
    $"53545220" $"0080"                     /* name: 'STR ' 128 */
    $"00000000" $"0000"                     /* no info string */
    $"49434F4E" $"0080"                     /* icon: 'ICON' 128 */
    $"00010000"                             /* version */
    $"00000008"                             /* componentHasMultiplePlatforms */
    $"0080"                                 /* icon family 128 (cpanel/bt_icon.r) */
    $"00000001"                             /* one platform: */
    $"80000000" $"50504363" $"0080" $"0002" /* flags, 'PPCc' 128, PowerPC */
};

data 'STR ' (128, purgeable) {
    $"0F" "Bluetooth Audio"
};

data 'vers' (1) {
    $"01002001" $"0000"                     /* 1.0d1 */
    $"0B" "18.7 audio3"
    $"1C" "18.7 audio3, Bluetooth Sound"
};

/* the icon of cpanel/bt_icon.r, for whoever wants the old kind */
data 'ICON' (128) {
    $"FFFFFFFF808000018080000188807F01"
    $"9481FFC19483FFE19487EFF19487E7F1"
    $"948FE3F9948FE1F9948FE0F9948F64F9"
    $"948F2679BE8F84F9A28FC1F9A28FE3F9"
    $"BE8FE3F9948FC1F9948F80F9948F2479"
    $"948F6679948FE4F9948FE0F9948FE1F9"
    $"9487E3F19487E7F19483EFE19481FFC1"
    $"88807F018080000180800001FFFFFFFF"
};

data 'PPCc' (128, sysheap, locked) {
    $$read("BluetoothSound.pef")
};
