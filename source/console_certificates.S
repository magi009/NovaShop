.section .rodata.novashop_ca, "a", %progbits
.balign 16
.global novashop_ca_start
.global novashop_ca_end
.hidden novashop_ca_start
.hidden novashop_ca_end
novashop_ca_start:
.incbin ".deps/torrent-player/assets/cacert.pem"
novashop_ca_end:
