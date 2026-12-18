ENTRY(start)
SECTIONS {
  .text 0x40100000 : { *(.literal*) *(.text*) . = ALIGN(4); }
  ASSERT(SIZEOF(.text) <= 1024, "ROM payload too large")
}
