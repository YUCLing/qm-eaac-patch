# Crash analysis — QQMusic dies to an injected x64 anti-cheat stub

## 1. Summary

Six user-mode crash dumps (QQMusic 22.81.3831.1106 and 22.95.3929.1224) plus
`QQMusic_ExceptCatch.log` all show the same signature:

| Field | Value |
|---|---|
| Exception | `0xC0000096` `EXCEPTION_PRIV_INSTRUCTION` |
| Faulting EIP | anonymous `MEM_PRIVATE` heap page + `0x6`, never inside a loaded module |
| Process | 32-bit QQMusic (WOW64; x86 `CONTEXT`, x64 `wow64cpu.dll` loaded) |
| Registers at fault | `EAX = 0x4e76af10`, `ECX = EDX = ESI = EDI = blob_base`, `EBX = 0` |
| Module owning EIP | none (`<unknown module>`) |
| Occurrence | only while a kernel anti-cheat game (Battlefield / Apex) is running |

## 2. What is on the faulting page

The page is an **x86-64 stub**; all six dumps contain the same instruction
sequence, with only addresses and one argument differing:

```asm
; decoded as x86-64
48 B8 <imm64>            movabs rax, 0x7ffb4e76af10   ; x64 ntdll function
48 B9 <imm64>            movabs rcx, 0x80746          ; thread handle (value varies)
BA 11 00 00 00           mov    edx, 0x11             ; ThreadHideFromDebugger
FF D0                    call   rax
48 B8 <imm64>            movabs rax, 0x7ffb4e76af10
48 B9 <imm64>            movabs rcx, 0x80746
BA 00 00 00 00           mov    edx, 0x0
FF D0                    call   rax
48 B8 <imm64>            movabs rax, 0x7ffb50e6d950   ; second x64 ntdll function
48 BA <imm64>            movabs rdx, blob+0x70
49 B8 <imm64>            movabs r8,  blob+0x68
48 C7 C1 FF FF FF FF     mov    rcx, -1               ; current process
41 B9 00 80 00 00        mov    r9d, 0x8000           ; MEM_RELEASE
FF E0                    jmp    rax
```

Both `0x7ffb…` targets are in x64 `ntdll.dll`. The first pair matches
`NtSetInformationThread(ThreadHandle, ThreadHideFromDebugger, 0, 0)`; the tail
matches `NtFreeVirtualMemory(-1, &Base, &Size, MEM_RELEASE)` — a hidden thread
that frees its own region. The bytes after the stub are zero padding plus two
self-references at `blob+0x68` / `blob+0x70`.

## 3. Why it faults at `blob+6`

The stub is executed in a 32-bit process, so x86 decoding applies:

```
48                 dec eax
B8 10 AF 76 4E     mov eax, 0x4e76af10     ; matches EAX in the dump
FB                 sti                     ; ring 3 -> #GP -> EXCEPTION_PRIV_INSTRUCTION
```

`48 B8` in x86 is `dec eax; mov eax, imm32`: the 4 bytes after `B8` become the
immediate, and the 5th byte of the x64 `movabs` immediate (at `blob+6`, e.g.
`0x096a0006`, `0x185c0006`, `0x019270006`) is `0xFB` = `STI`. In user mode
`STI` raises `#GP(0)`, surfaced as `EXCEPTION_PRIV_INSTRUCTION` at that address.
The register state in every dump reflects exactly this decode.

## 4. Why QQMusic dies

`EXCEPTION_PRIV_INSTRUCTION` is raised on the injected thread and is not
handled. QQMusic's exception module (`ExceptCatch.dll`) installs a
process-level `SetUnhandledExceptionFilter`; on an unhandled exception it
writes `MiniDumpWriteDump`, records the crash, and the process is terminated
(`TerminateProcess`). The 6 `.dmp` files and `QQMusic_ExceptCatch.log` are the
output of that path. The other 103 threads in the dumps sit in normal `ntdll`
wait states; only the one injected thread executes the stub.

## 5. Evidence across all dumps

| Dump | QQMusic version | Fault EIP | `movabs` target / arg |
|---|---|---|---|
| `…242.38-261227235102` | 22.81.3831.1106 | `0x096a0006` | `0x7ffb4e76af10`, `0x80746` |
| `…370.04-261228001442` | 22.81.3831.1106 | `0x1fb70006` | `0x7ffb4e76af10`, `0x80746` |
| `…204.13-261227231932` | 22.81.3831.1106 | `0x19270006` | `0x7ffb4e76af10`, `0x5074a` |
| `…204.88-261227230655` | 22.81.3831.1106 | `0x01520006` | `0x7ffb4e76af10`, `0x5074a` |
| `…199.39-261228140823` | 22.81.3831.1106 | `0x185c0006` | `0x7ffb4e76af10`, `0xc00e4` |
| `…210.69-261228143439` | 22.95.3929.1224 | `0x00c10006` | `0x7ffb4e76af10`, `0x16066a` |

The same stub layout and the same two x64 ntdll targets appear across two
QQMusic versions. The page is not in any module's memory range, and no
anti-cheat user-mode module appears in the dumps (those components are kernel
drivers).

## 6. Attribution

- The failing code is **not part of QQMusic**: EIP is a heap page outside every
  loaded module, and the payload is x64 code calling 64-bit ntdll exports.
- The injection is external and targets the process from kernel mode: it runs
  only while a game with a kernel anti-cheat (Battlefield: EA Anti-Cheat;
  Apex: Easy Anti-Cheat) is active, and it is an architecture-independent
  injector that did not account for WOW64 targets.
- **VMProtect is not involved**: `CommonFunction.dll` is the only module with
  VMProtect markers, the marker-wrapped crypto functions are present as plain
  32-bit code in this build, and none of them (or the VMProtect SDK) appears in
  the crash path.

## 7. Verification scope

Verified by parsing each minidump (exception record, thread context, module
list, memory map and raw bytes at the faulting page) and by reading QQMusic's
`ExceptCatch.dll`. Not verified: the kernel driver's side of the injection,
since user-mode dumps do not include kernel stacks or driver modules; a
kernel-mode dump taken during reproduction would be needed to name the
injecting driver definitively.
