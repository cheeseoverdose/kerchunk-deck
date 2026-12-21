/*----------------------------------------------*/
/* TJpgDec System Configurations R0.03          */
/* Kerchunk Deck's settings: RGB565 out (the    */
/* frame's format), table clipping, the fastest */
/* Huffman decoding (6 KB more of the pool)     */
/*----------------------------------------------*/

#define JD_SZBUF        512
#define JD_FORMAT       1
#define JD_USE_SCALE    0
#define JD_TBLCLIP      1
#define JD_FASTDECODE   2
#define JD_DEFAULT_HUFFMAN 0

/* The ESP32-S3's ROM holds an older TJpgDec under the same names: these are this copy's */
#define jd_prepare kd_jd_prepare
#define jd_decomp  kd_jd_decomp
