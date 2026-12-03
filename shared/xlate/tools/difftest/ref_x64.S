.intel_syntax noprefix
.text

.globl _xref_run
.globl _xref_resume

_xref_run:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    sub rsp, 8
    mov [rip + g_hostRsp], rsp
    mov [rip + g_out], rsi
    mov [rip + g_code], rdx
    movdqu xmm0, [rdi + 160]
    movdqu xmm1, [rdi + 176]
    movdqu xmm2, [rdi + 192]
    movdqu xmm3, [rdi + 208]
    movdqu xmm4, [rdi + 224]
    movdqu xmm5, [rdi + 240]
    movdqu xmm6, [rdi + 256]
    movdqu xmm7, [rdi + 272]
    movdqu xmm8, [rdi + 288]
    movdqu xmm9, [rdi + 304]
    movdqu xmm10, [rdi + 320]
    movdqu xmm11, [rdi + 336]
    movdqu xmm12, [rdi + 352]
    movdqu xmm13, [rdi + 368]
    movdqu xmm14, [rdi + 384]
    movdqu xmm15, [rdi + 400]
    ldmxcsr [rdi + 152]
    push qword ptr [rdi + 416]
    popfq
    mov rax, [rdi + 0]
    mov rcx, [rdi + 8]
    mov rdx, [rdi + 16]
    mov rbx, [rdi + 24]
    mov rsp, [rdi + 32]
    mov rbp, [rdi + 40]
    mov rsi, [rdi + 48]
    mov r8, [rdi + 64]
    mov r9, [rdi + 72]
    mov r10, [rdi + 80]
    mov r11, [rdi + 88]
    mov r12, [rdi + 96]
    mov r13, [rdi + 104]
    mov r14, [rdi + 112]
    mov r15, [rdi + 120]
    mov rdi, [rdi + 56]
    jmp qword ptr [rip + g_code]

_xref_resume:
    mov [rip + g_tmp], rax
    mov rax, [rip + g_out]
    mov [rax + 8], rcx
    mov [rax + 16], rdx
    mov [rax + 24], rbx
    mov [rax + 32], rsp
    mov [rax + 40], rbp
    mov [rax + 48], rsi
    mov [rax + 56], rdi
    mov [rax + 64], r8
    mov [rax + 72], r9
    mov [rax + 80], r10
    mov [rax + 88], r11
    mov [rax + 96], r12
    mov [rax + 104], r13
    mov [rax + 112], r14
    mov [rax + 120], r15
    mov rcx, [rip + g_tmp]
    mov [rax + 0], rcx
    mov rsp, [rip + g_hostRsp]
    pushfq
    pop rcx
    mov [rax + 416], rcx
    movdqu [rax + 160], xmm0
    movdqu [rax + 176], xmm1
    movdqu [rax + 192], xmm2
    movdqu [rax + 208], xmm3
    movdqu [rax + 224], xmm4
    movdqu [rax + 240], xmm5
    movdqu [rax + 256], xmm6
    movdqu [rax + 272], xmm7
    movdqu [rax + 288], xmm8
    movdqu [rax + 304], xmm9
    movdqu [rax + 320], xmm10
    movdqu [rax + 336], xmm11
    movdqu [rax + 352], xmm12
    movdqu [rax + 368], xmm13
    movdqu [rax + 384], xmm14
    movdqu [rax + 400], xmm15
    cld
    add rsp, 8
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret

.data
.p2align 3
g_hostRsp: .quad 0
g_out: .quad 0
g_code: .quad 0
g_tmp: .quad 0
