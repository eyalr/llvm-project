from pathlib import Path
s=Path("sqlite.s").read_text()
a=s.index('\nsqlite3BtreeTableMoveto:')
b=s.index('\n.Lfunc_end',a)
f=s[a:b]
# Independent binaries avoid disturbing the second site with the first probe.
for site,addr,before in [('index','(%r8,%r9,2)','movzbl\t(%r8,%r9,2), %r12d'),('cell','(%r9)','testb\t%bl, %bl\n\tje\t.LBB621_13')]:
 assert f.count(before)==1
 p=f.index('\t'+before)
 code=f'''
 decl ticks_left(%rip)
 jnz .Lskip_probe
 movl $127,ticks_left(%rip)
 pushq %rax
 pushq %rdx
 pushq %rcx
 pushq %r10
 pushq %r11
 lfence
 rdtsc
 movl %eax,%r10d
 lfence
 movzbl {addr},%eax
 rdtscp
 subl %r10d,%eax
 movl %eax,%r11d
 lfence
 rdtsc
 movl %eax,%r10d
 lfence
 movzbl {addr},%eax
 rdtscp
 subl %r10d,%eax
 lfence
 cmpl $2048,%eax
 jae .Ldrop
 cmpl $2048,%r11d
 jae .Ldrop
 movl cnt(%rip),%ecx
 cmpl $1048576,%ecx
 jae .Ldrop
 leaq pairs(%rip),%rdx
 movl %r11d,(%rdx,%rcx,8)
 movl %eax,4(%rdx,%rcx,8)
 incl cnt(%rip)
 jmp .Lrestore
.Ldrop:
 incl drops(%rip)
.Lrestore:
 popq %r11
 popq %r10
 popq %rcx
 popq %rdx
 popq %rax
.Lskip_probe:
'''
 # This leaf has a stack frame. Keep its red zone untouched.
 code=code.replace(' pushq %rax',' leaq -128(%rsp),%rsp\n pushq %rax').replace(' popq %rax',' popq %rax\n leaq 128(%rsp),%rsp')
 Path(site+'.s').write_text(s[:a]+f[:p]+code+f[p:]+s[b:]+'''
 .data
 .globl ticks_left,cnt,drops,pairs
 .p2align 3
 ticks_left: .long 127
 cnt: .long 0
 drops: .long 0
 .bss
 .p2align 6
 pairs: .zero 8388608
''')
