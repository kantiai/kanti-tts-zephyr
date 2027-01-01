# Kanti TTS for Zephyr

**Give a Zephyr device a voice.** Kanti turns English text into speech on the chip itself: text to speech (TTS) with no network, no cloud and no API key.

[![Type a sentence and hear it made in your browser](https://raw.githubusercontent.com/kantiai/kanti-tts/main/assets/card.png)](https://kantiai.com/?utm_source=zephyr&utm_medium=listing)

[Hear it at kantiai.com](https://kantiai.com/?utm_source=zephyr&utm_medium=listing) · [All toolkits](https://github.com/kantiai/kanti-sdk) · [A voice of your own](https://kantiai.com/for-products/)

## Start

1. Add the module to your `west.yml` and run `west update`:

```yaml
manifest:
  projects:
    - name: kanti-tts
      url: https://github.com/kantiai/kanti-tts-zephyr
      revision: v1.0.2
      path: modules/lib/kanti-tts
```

2. Add two lines to `prj.conf`:

```
CONFIG_KANTI_TTS=y
CONFIG_MAIN_STACK_SIZE=12288
```

3. Speak:

```c
#include <kanti.h>

static int play(const int16_t *pcm, size_t samples, void *user)
{
	/* send this block to your I2S or DAC driver */
	return 0;
}

kanti_stream("Your parcel is here.", KANTI_SEED, play, NULL);
```

The sound is 24 kHz, 16-bit, mono. It arrives block by block, so you never need memory for the whole sentence. Return 0 from the callback to go on, or anything else to stop.

Or build the sample: `west build -b nucleo_h743zi modules/lib/kanti-tts/samples/hello`.

## What it needs

The whole sample program, with Zephyr, the engine and the voice, measured with version 1.0.1. Version 1.0.2 needs 14 KB less RAM:

| Board | Flash | RAM |
|---|---|---|
| Raspberry Pi Pico 2 | 321 KB | 281 KB |
| ST NUCLEO-H743ZI | 324 KB | 298 KB |
| Nordic nRF5340 DK | 326 KB | 281 KB |
| NXP i.MX RT1060-EVK | 338 KB | 281 KB |

These four are built by GitHub and were not run on a real board yet. If one fails for you, please [open an issue](https://github.com/kantiai/kanti-tts-zephyr/issues).

Set `CONFIG_KANTI_TTS_COMPACT=y` to use less RAM and more flash. Call it from a thread with a 12 KB stack. Only one sentence can be made at a time: a second call gets `KANTI_BUSY`.

## Test

The test speaks 50 sentences and compares every sample. It passes on a PC (`native_sim`) and on an Arm Cortex-M3 that QEMU emulates (`mps2/an385`), with Zephyr 4.5.

```sh
west twister -T modules/lib/kanti-tts --platform native_sim/native/64
```

## Licence

Apache-2.0 for the code and the voice. Keep [NOTICE](NOTICE) and [CMUDICT-LICENSE](CMUDICT-LICENSE) with it.
