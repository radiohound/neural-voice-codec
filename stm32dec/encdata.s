.section .rodata
.balign 8
.global speech
.global speechEnd
speech: .incbin "../tdeckenc/bench.s16"
speechEnd:
.balign 8
.global books
books: .incbin "../tdeckenc/tables.bin"
.balign 8
.global qtables
qtables: .incbin "build/qtables.bin"
.balign 8
.global qnorms
qnorms: .incbin "build/qnorms.bin"
