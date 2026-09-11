//
// SPI3_I2S_TX.cs — Custom Renode peripheral standing in for spi3/I2S3 on the
// STM32F4Discovery, so that DMA1 Stream5's writes to SPI3->DR (this
// firmware's CS43L22 playback DMA, memory-to-peripheral) are actually
// visible and captured, instead of being silently dropped.
//
// Why this exists (both points verified empirically against Renode 1.16.1,
// and the second confirmed by reading Renode's own source --
// renode-infrastructure's STM32DMA.cs / DmaEngine.cs / PeripheralRegister.cs
// on GitHub):
//
//   1. Renode's stock SPI.STM32SPI model (the one the base platform's
//      stm32f4.repl assigns to spi3) only implements 32-bit (DoubleWord) bus
//      access. DMA1 Stream5 is configured PSIZE=HalfWord, so every DMA-driven
//      transfer to DR arrives as a 16-bit Word access -- which the stock
//      model logs as "Attempted Word write isn't supported by the
//      peripheral" and drops. This model implements IWordPeripheral too, so
//      those writes land.
//
//   2. Renode's STM32DMA controller does the *entire* memory-to-peripheral
//      transfer as one instantaneous bulk copy the moment DMA_SxCR.EN is
//      set (see StmDMA.cs: Stream.HandleEnable() -> PerformTransfer()), and
//      has no circular-mode reload at all (CIRC is a WithTaggedFlag stub
//      with zero behavioral effect). Real hardware relies on CIRC to keep
//      re-arming the stream so audio_out.c's DMA1_Stream5_IRQHandler can
//      keep refilling dac_buf with newly-arrived samples; Renode's model
//      does that exactly once and then stops forever. So the only data this
//      peripheral will ever see is whatever was in dac_buf at the moment
//      DMA was enabled -- the pre-fill silence loop in audio_out_init(),
//      not real streamed audio. This is a genuine Renode limitation, not
//      something fixable from this peripheral's side; see the "Renode"
//      section of ../README.md.
//
// Every 16-bit value written to DR is captured to /tmp/audio_out_capture.raw,
// flushed after every write -- Renode's embedded Python file objects (used
// by an earlier version of this capture, before this class existed) were
// found to silently drop unflushed data when Renode isn't shut down
// cleanly, and the same caution applies here even though this is now plain
// .NET I/O.
//
// Loaded the same way as CS43L22.cs (i @renode/SPI3_I2S_TX.cs) and
// instantiated in place of the stock spi3 -- see spi3_override.repl for why
// that requires `sysbus Unregister spi3` first rather than a normal repl
// `using` override.
//

using System.IO;
using Antmicro.Renode.Core;
using Antmicro.Renode.Logging;
using Antmicro.Renode.Peripherals.Bus;

namespace Antmicro.Renode.Peripherals.SPI
{
    public class SPI3_I2S_TX : IDoubleWordPeripheral, IWordPeripheral, IKnownSize
    {
        public SPI3_I2S_TX(Machine machine)
        {
            captureFile = new FileStream("/tmp/audio_out_capture.raw", FileMode.Create, FileAccess.Write);
            Reset();
        }

        public ushort ReadWord(long offset)
        {
            return (ushort)ReadDoubleWord(offset);
        }

        public void WriteWord(long offset, ushort value)
        {
            WriteDoubleWord(offset, value);
        }

        public uint ReadDoubleWord(long offset)
        {
            switch(offset)
            {
            case 0x00: return cr1;
            case 0x04: return cr2;
            case 0x08: return 0x0002; // SR: TXE always set, nothing else modeled
            case 0x0C: return dr;
            case 0x1C: return i2scfgr;
            case 0x20: return i2spr;
            default:
                this.Log(LogLevel.Warning, "Unhandled read from offset 0x{0:X}", offset);
                return 0;
            }
        }

        public void WriteDoubleWord(long offset, uint value)
        {
            switch(offset)
            {
            case 0x00:
                cr1 = value;
                break;
            case 0x04:
                cr2 = value;
                break;
            case 0x0C:
                dr = value;
                captureFile.WriteByte((byte)(value & 0xFF));
                captureFile.WriteByte((byte)((value >> 8) & 0xFF));
                captureFile.Flush();
                break;
            case 0x1C:
                i2scfgr = value;
                break;
            case 0x20:
                i2spr = value;
                break;
            default:
                this.Log(LogLevel.Warning, "Unhandled write to offset 0x{0:X}: 0x{1:X}", offset, value);
                break;
            }
        }

        public void Reset()
        {
            cr1 = 0;
            cr2 = 0;
            dr = 0;
            i2scfgr = 0;
            i2spr = 0x0002; // real hardware I2SPR reset value
        }

        public long Size => 0x400;

        private uint cr1;
        private uint cr2;
        private uint dr;
        private uint i2scfgr;
        private uint i2spr;

        private readonly FileStream captureFile;
    }
}
