movzbl (%r8,%r9,2),%r12d
movzbl 1(%r8,%r9,2),%r9d
shll $8,%r12d
orl %r12d,%r9d
movbew (%r8,%r9,2),%r9w
movzwl %r9w,%r9d
