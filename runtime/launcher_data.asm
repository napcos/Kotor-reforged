; Files that the launcher carries inside the program
global logo_png, logo_png_end, icon_png, icon_png_end, font_text, font_text_end, font_title, font_title_end, font_cyrillic
%ifidn __OUTPUT_FORMAT__, win64
section .rdata rdata align=16
%endif
%ifidn __OUTPUT_FORMAT__, elf64
section .rodata
%endif
align 16
logo_png:   incbin "../logo.png"
logo_png_end:
align 16
icon_png:   incbin "../tools/release/kotor-reforged.png"
icon_png_end:
align 16
font_text:  incbin "../third_party/rajdhani/Rajdhani-Medium.ttf"
font_text_end:
align 16
font_title: incbin "../third_party/rajdhani/Rajdhani-SemiBold.ttf"
font_title_end:
align 16
font_cyrillic: incbin "../third_party/fira/FiraSansCondensed-SemiBold.ttf"
%ifidn __OUTPUT_FORMAT__, elf64
section .note.GNU-stack noalloc noexec nowrite progbits
%endif
