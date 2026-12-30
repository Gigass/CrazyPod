#define ASM
#include "config.h"
#include "cpu.h"

ENTRY(start)

OUTPUT_FORMAT(elf32-littlearm)
OUTPUT_ARCH(arm)
STARTUP(target/arm/s5l8702/crt0.o)

#define PLUGINSIZE PLUGIN_BUFFER_SIZE
#define CODECSIZE CODEC_SIZE

#define IRAMORIG 0x0
#define DRAMORIG 0x08000000

/* End of the audio buffer, where the codec buffer starts */
#define ENDAUDIOADDR  (DRAMORIG + DRAMSIZE)

#define DRAMSIZE (DRAM_SIZE - PLUGINSIZE - CODECSIZE - TTB_SIZE)
#define CODECORIG (ENDAUDIOADDR)
#define IRAMSIZE (48*1024)  /* 256KB total - 48KB for core, 200KB for codecs */

/* Where the codec buffer ends, and the plugin buffer starts */
#define ENDADDR (ENDAUDIOADDR + CODECSIZE)

MEMORY
{
    IRAM : ORIGIN = IRAMORIG, LENGTH = IRAMSIZE
    DRAM : ORIGIN = DRAMORIG, LENGTH = DRAMSIZE
}

SECTIONS
{
    loadaddress = DRAMORIG;

    .intvect : {
        _intvectstart = . ;
        *(.intvect)
        _intvectend = _newstart ;  
    } >IRAM AT> DRAM
    _intvectcopy = LOADADDR(.intvect) ;

    .text :
    {
        _loadaddress = .;
        _textstart = .;
        *(.init.text)
        *(.text*)
        *(.glue_7)
        *(.glue_7t)
        . = ALIGN(0x4);
    } > DRAM

    .rodata :
    {
        *(.rodata*)
        . = ALIGN(0x4);
    } > DRAM

    .data :
    {
        *(.data*)
        . = ALIGN(0x4);
    } > DRAM

    /DISCARD/ :
    {
        *(.eh_frame)
    }

    .iram :
    {
        _iramstart = .;
        *(.icode*)
        *(.irodata*)
        *(.idata*)
        . = ALIGN(0x4);
        _iramend = .;
    } > IRAM AT> DRAM
    _iramcopy = LOADADDR(.iram) ;

    .ibss (NOLOAD) :
    {
        _iedata = .;
        *(.qharray)
        *(.ibss*)
        . = ALIGN(0x4);
        _iend = .;
    } > IRAM

    .stack ALIGN(8) (NOLOAD) :
    {
       *(.stack)
       . = ALIGN(8);
#ifdef CRAZYPOD_IAP_SIMPLE_REMOTE
       /* Keep the original IRQ and FIQ addresses. main now uses DRAM. */
       . += 0x1f80;
#else
       stackbegin = .;
       _stackbegin = .;
       . += 0x2000;
       stackend = .;
       _stackend = .;
#endif
       _irqstackbegin = .;
       . += 0x400;
       _irqstackend = .;
       _fiqstackbegin = .;
       . += 0x400;
       _fiqstackend = .;
    } > IRAM
    ASSERT(((_stackbegin | _stackend | _irqstackbegin |
             _irqstackend | _fiqstackbegin | _fiqstackend) & 7) == 0,
           "s5l8702 stacks must be 8-byte aligned")

    .bss (NOLOAD) :
    {
       _edata = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(0x4);
       _end = .;
    } > DRAM

#ifdef CRAZYPOD_IAP_SIMPLE_REMOTE
    /* The notes recovery path alone nests over 28 KiB during main().
     * crt0 initializes this region before main, and the scheduler checks
     * the same lower bound. Keep the buffer allocator above the stack. */
    .main_stack (NOLOAD) :
    {
        . = ALIGN(32);
        stackbegin = .;
        _stackbegin = .;
        . += 0x10000;
        stackend = .;
        _stackend = .;
    } > DRAM
#endif

    .audiobuf (NOLOAD) :
    {
        . = ALIGN(4);
        _audiobuffer = .;
        audiobuffer = .;
    } > DRAM

#ifdef CRAZYPOD_IAP_SIMPLE_REMOTE
    ASSERT(ABSOLUTE(stackbegin) >= ABSOLUTE(_end),
           "CrazyPod main stack overlaps BSS")
    ASSERT(ABSOLUTE(stackend) <= ABSOLUTE(audiobuffer),
           "CrazyPod main stack overlaps audio buffer")
    ASSERT(ABSOLUTE(stackend) - ABSOLUTE(stackbegin) == 0x10000,
           "CrazyPod main stack size")
    ASSERT(((ABSOLUTE(stackbegin) | ABSOLUTE(stackend)) & 31) == 0,
           "CrazyPod main stack alignment")
#endif

    .audiobufend ENDAUDIOADDR (NOLOAD) :
    {
        audiobufend = .;
        _audiobufend = .;
    } > DRAM

    .codec CODECORIG (NOLOAD) :
    {
        codecbuf = .;
        _codecbuf = .;
    } > DRAM

    .plugin ENDADDR (NOLOAD) :
    {
        _pluginbuf = .;
        pluginbuf = .;
    }
}
