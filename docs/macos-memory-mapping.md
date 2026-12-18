# macOS memory mapping investigation

This is mostly AI output because i am very sleepy on a Friday night rn

The macOS diagnostic run recorded these entries:

```text
mapping diagnostic shared entry requested_size=0x4040000 entry_size=0x4040000 source=0x105293000 result=0
mapping diagnostic map offset=0x100000 size=0x1000 requested=0x325493000 returned=0x325493000 protection=0x3 result=0
mapping diagnostic logical expected mapped requested=0x325493000 result=0 region=0x325493000 size=0x4040000 protection=0x3 max_protection=0x3 shared=0 offset=0x0
```

The first entry shows the shared entry is `0x4040000` bytes (about 64 MiB). The second shows a successful request for `0x1000` bytes (4 KiB) at backing offset `0x100000` (1 MiB). The third reports a region at the requested destination covering `0x4040000` bytes with offset zero. These are selected log lines; output from different streams can be interleaved.

The sequence shows the calls in `PageTableHostMappingTest.Basic` on the 4 KiB-page macOS runner. Initialization and the later mapping use the macOS implementation of `MemArena`.

```mermaid
sequenceDiagram
    participant Test as PageTableHostMappingTest
    participant MMU as PowerPC MMU
    participant Mem as MemoryManager
    participant Arena as MemArena (Darwin)
    participant Mach as macOS Mach VM

    Note over Test,Mach: Setup
    Test->>Mem: Init()
    Mem->>Arena: GrabSHMSegment(0x4040000)
    Arena->>Mach: vm_allocate()
    Arena->>Mach: mach_make_memory_entry_64(MAP_MEM_VM_SHARE)
    Mach-->>Arena: entry size 0x4040000
    Test->>Mem: InitFastmemArena()
    Mem->>Arena: ReserveMemoryRegion() and MapInMemoryRegion()

    Note over Test,Mach: Create one page table mapping
    Test->>Test: Basic() calls AddMapping()
    Test->>Test: AddMapping() calls SetPTE()
    Test->>MMU: InvalidateTLBEntry(logical_address)
    MMU->>MMU: PageTableUpdated()
    MMU->>Mem: AddPageTableMapping(logical, physical, true)
    Mem->>Mem: AddHostPageTableMapping(logical, physical, true, 0x1000)
    Mem->>Arena: MapInMemoryRegion(0x100000, 0x1000, destination, true)
    rect rgb(90, 30, 30)
    Note over Arena,Mach: ⚠️ SUSPECTED ISSUE ⚠️<br/>This entry may not support mapping a slice.
    end
    Arena->>Mach: vm_map(entry, offset 0x100000, size 0x1000, destination)
    Mach-->>Arena: success and destination address
    Note over Arena,Mach: 4 KiB requested<br/>Entire entry observed
    Arena-->>Mem: destination address

    Note over Test,Mach: Inspect the result
    Test->>Test: ExpectMapped(logical, physical)
    Test->>Mach: mach_vm_region(destination)
    Mach-->>Test: region size 0x4040000 and offset 0
    Note over Test,Mach: Expected a 4 KiB view starting at backing offset 1 MiB.<br/>Observed a region covering the whole entry starting at offset 0.
    Test->>Test: Physical and logical values differ
    Test->>Test: Next page does not fault as expected
```

The diagnostic log establishes the request and observed region. The Mach entry created with `MAP_MEM_VM_SHARE` is the suspected source of the mismatch; a replacement needs validation on macOS. Diagnostic output can appear out of order because it uses different output streams.






## Potential impact on the main app

The test confirms incorrect fast-memory mapping behavior on the Intel macOS runner. The app uses the same macOS memory arena, but the game-level symptoms below have not been reproduced or confirmed:

- **Incorrect CPU memory access:** the JIT could read or write the wrong emulated memory if a fast-memory view uses the wrong backing offset.
- **Missed page faults:** addresses that should be inaccessible may be accessible, bypassing Dolphin's handling of those accesses.
- **Memory views disagreeing:** startup creates RAM and other memory views through the same kind of Mach entry. Whether those views also have incorrect offsets needs a separate check.
- **Rollback and other downstream effects:** if CPU and RAM views disagree, rollback could capture or restore incorrect data. Graphics, audio, and device code also consume emulated memory, so they could be affected; desyncs, crashes, and visual or audio corruption remain possible symptoms, not observed results.

Fast-memory arena use depends on configuration and initialization. The diagnostic run used Intel macOS; Apple Silicon behavior has not been established. The oversized region is virtual address space, and the log does not establish how much additional physical RAM was used.
