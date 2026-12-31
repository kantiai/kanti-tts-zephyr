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
      revision: v1.0.1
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

The sizes for each board are in the [test run](https://github.com/kantiai/kanti-tts-zephyr/actions).

Set `CONFIG_KANTI_TTS_COMPACT=y` to use less RAM and more flash. Call it from a thread with a 12 KB stack. Only one sentence can be made at a time: a second call gets `KANTI_BUSY`.

## Test

The test speaks 50 sentences and compares every sample.

```sh
west twister -T modules/lib/kanti-tts --platform native_sim/native/64
```

## Licence

Apache-2.0 for the code and the voice. Keep [NOTICE](NOTICE) and [CMUDICT-LICENSE](CMUDICT-LICENSE) with it.
