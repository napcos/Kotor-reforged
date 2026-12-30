; Crossing between the converted program and the runtime, for Linux and Windows.
;
; The converted program keeps its own 32-bit stack in r11d and never uses the host stack, so
; every call out of it can restart from the host stack pointer of the innermost guest_call.
; When an exception of the game skips some callbacks, their frames are dropped here: a frame
; is dead once the program's stack is above the point where the frame began.

DEFAULT REL
%include "offsets.inc"

global guest_enter, guest_leave, guest_out
extern guest_dispatch

section .text

%ifidn __OUTPUT_FORMAT__, win64
  %define ARG1 rcx
  %define ARG2 rdx
  %define SHADOW 32
%else
  %define ARG1 rdi
  %define ARG2 rsi
  %define SHADOW 0
%endif

%macro LOAD_GUEST 0
        mov eax, [r8+G_EAX]
        mov ecx, [r8+G_ECX]
        mov edx, [r8+G_EDX]
        mov ebx, [r8+G_EBX]
        mov ebp, [r8+G_EBP]
        mov esi, [r8+G_ESI]
        mov edi, [r8+G_EDI]
        mov r11d, [r8+G_ESP]
        mov r9d, [r8+G_EIP]
        jmp r9
%endm

; drop the frames that the program has already left
%macro DROP_FRAMES 0
%%again:
        cmp r11d, [r8+G_FRAME_ESP]
        jbe %%live
        mov r9, [r8+G_HOST_SP]
        mov eax, [r9+SHADOW+8]
        mov [r8+G_FRAME_ESP], eax
        mov rax, [r9+SHADOW]
        mov [r8+G_HOST_SP], rax
        jmp %%again
%%live:
%endm

; void guest_enter(Guest *)   the registers to start with are in the structure
guest_enter:
        push rbx
        push rbp
        push r12
        push r13
        push r14
        push r15
%if SHADOW
        push rsi
        push rdi
        sub rsp, 168
        movaps [rsp], xmm6
        movaps [rsp+16], xmm7
        movaps [rsp+32], xmm8
        movaps [rsp+48], xmm9
        movaps [rsp+64], xmm10
        movaps [rsp+80], xmm11
        movaps [rsp+96], xmm12
        movaps [rsp+112], xmm13
        movaps [rsp+128], xmm14
        movaps [rsp+144], xmm15
%else
        sub rsp, 8
%endif
        mov r8, ARG1
        sub rsp, SHADOW+16
        mov rax, [r8+G_HOST_SP]
        mov [rsp+SHADOW], rax
        mov eax, [r8+G_FRAME_ESP]
        mov [rsp+SHADOW+8], rax
        mov [r8+G_HOST_SP], rsp
        mov eax, [r8+G_NEW_FRAME]
        mov [r8+G_FRAME_ESP], eax
        LOAD_GUEST

; the program returned from a callback; r8 = Guest *
guest_leave:
        mov [r8+G_EAX], eax
        mov [r8+G_EDX], edx
        mov [r8+G_ESP], r11d
        DROP_FRAMES
        mov rsp, [r8+G_HOST_SP]
        mov rax, [rsp+SHADOW]
        mov [r8+G_HOST_SP], rax
        mov eax, [rsp+SHADOW+8]
        mov [r8+G_FRAME_ESP], eax
        add rsp, SHADOW+16
%if SHADOW
        movaps xmm6, [rsp]
        movaps xmm7, [rsp+16]
        movaps xmm8, [rsp+32]
        movaps xmm9, [rsp+48]
        movaps xmm10, [rsp+64]
        movaps xmm11, [rsp+80]
        movaps xmm12, [rsp+96]
        movaps xmm13, [rsp+112]
        movaps xmm14, [rsp+128]
        movaps xmm15, [rsp+144]
        add rsp, 168
        pop rdi
        pop rsi
%else
        add rsp, 8
%endif
        pop r15
        pop r14
        pop r13
        pop r12
        pop rbp
        pop rbx
        ret

; the program called import r10d; r8 = Guest *
guest_out:
        mov [r8+G_EAX], eax
        mov [r8+G_ECX], ecx
        mov [r8+G_EDX], edx
        mov [r8+G_EBX], ebx
        mov [r8+G_EBP], ebp
        mov [r8+G_ESI], esi
        mov [r8+G_EDI], edi
        mov [r8+G_ESP], r11d
        cld
        DROP_FRAMES
        mov rsp, [r8+G_HOST_SP]
        mov r12, r8
%if SHADOW
        mov rcx, r8
        mov edx, r10d
%else
        mov rdi, r8
        mov esi, r10d
%endif
        call guest_dispatch
        mov r8, r12
        LOAD_GUEST

%ifidn __OUTPUT_FORMAT__, elf64
section .note.GNU-stack noalloc noexec nowrite progbits
%endif
