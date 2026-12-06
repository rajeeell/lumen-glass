; Copyright 2026 The Lumen Glass Authors
; SPDX-License-Identifier: Apache-2.0
;
; The probe's stubs (see src/dwm/handshake.h): 256 of them, lumen_stub_00 to
; lumen_stub_FF. Each counts the call, notes rcx and rdx, and jumps on to the
; original function. It touches no other register and no stack, so the
; original runs exactly as if called directly. Offsets are those of
; ProbeData: calls at 0, lastThis at 2048, lastArgument at 4096, original at
; 6144. Each starts on 16 bytes, as Control Flow Guard expects of call targets.

EXTERN g_lumenProbe:BYTE

STUB MACRO hi, lo
ALIGN 16
lumen_stub_&hi&&lo& PROC
    lock inc qword ptr [g_lumenProbe + 0&hi&&lo&h * 8]
    mov qword ptr [g_lumenProbe + 2048 + 0&hi&&lo&h * 8], rcx
    mov qword ptr [g_lumenProbe + 4096 + 0&hi&&lo&h * 8], rdx
    jmp qword ptr [g_lumenProbe + 6144 + 0&hi&&lo&h * 8]
lumen_stub_&hi&&lo& ENDP
ENDM

.code

IRP hi, <0,1,2,3,4,5,6,7,8,9,A,B,C,D,E,F>
    IRP lo, <0,1,2,3,4,5,6,7,8,9,A,B,C,D,E,F>
        STUB hi, lo
    ENDM
ENDM

END
