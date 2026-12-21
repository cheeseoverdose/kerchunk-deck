# TJpgDec

ChaN's Tiny JPEG Decompressor, R0.03, decodes the aerial photo tiles (`main/tiles.c`) on the T-Deck and in the
simulator. `tjpgd.c` and `tjpgd.h` are unchanged from `esp_jpeg/tjpgd/` in
[espressif/idf-extra-components](https://github.com/espressif/idf-extra-components) (commit eb8eab7), where they
carry ChaN's licence in their header: free software, no warranty, no restriction on use, and redistributions of the
source must keep the copyright notice. Espressif's additions there (`JD_DEFAULT_HUFFMAN`) are switched off.
`tjpgdcnf.h` is Kerchunk Deck's own configuration: RGB565 out, table clipping, the fastest Huffman decoding, and
names of its own (`kd_jd_prepare`, `kd_jd_decomp`), as the ESP32-S3's ROM has an older TJpgDec under the usual ones.
