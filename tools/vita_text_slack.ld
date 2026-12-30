/* Linker script fragment (GNU ld, INSERT form: it extends the default script) added to every executable by the top-level
 * CMakeLists.txt.
 *
 * vita-elf-create appends the SCE module data (module info, import stubs; about 2 KiB now) to the end of the text
 * segment, in the gap before the data segment. The linker puts the data segment at the next 64 KiB boundary after the
 * text, and the gap can be almost zero: when the text segment ends less than about 2 KiB below that boundary,
 * vita-elf-create aborts with "Cannot allocate N bytes for SCE data at end of segment 0; segment 1 overlaps".
 * Whether that happens depends on the code size, so any change can trigger or hide it.
 *
 * The location counter is advanced here after the last text section, without a section: the data segment is placed
 * from the advanced position, so the gap between the end of the text segment and the data segment is at least 16 KiB
 * whatever the code size. Nothing is added to the file. Only a virtual address gap, not seen on a console.
 * docs/BUILD.md "vita-elf-create: SCE data at the end of the text segment".
 */
SECTIONS
{
  . = . + 0x4000;
}
INSERT AFTER .eh_frame;
