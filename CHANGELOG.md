# Changelog

## 1.0.3 (1 January 2027)

The voice is now [Kanti Tiny 1.0.3](https://github.com/kantiai/kanti-tts/blob/main/CHANGELOG.md). This entry covers everything since 1.0.1, because version 1.0.2 was not released here.

- **Less memory.** The voice needs 14 KB less RAM.
- **Faster.** Cortex-M7 and Cortex-M33 chips, such as the STM32H7 and the Pico 2, do the same work with about 3.4 times fewer instructions, counted in an emulator of the processor.
- **Better reading.** Times with seconds (`10:30:15`), ratios (`16:9`), network addresses (`192.168.1.20`), units such as `Mbps`, `Ω` and `m²`, minus signs in `(-12.5°C)`, and names such as Škoda and Łódź. Prices and minus signs were contributed by [langrenlibai](https://github.com/langrenlibai). Accented letters were reported by [rxolve](https://github.com/rxolve), and network addresses, seconds and device initials such as SSID by [gtxaspec](https://github.com/gtxaspec).
- **Short lines stay right.** On a chip, version 1.0.2 of the voice read some of them worse than 1.0.1: it said "one two" for `1/2` and "no. five" for `No. 5`, and left out the `=`. Ranges with a unit (`10-20kg`), timers (`45:30`) and a few words such as `Schedule IV` and "live album" were wrong too. That is fixed, and they sound as in 1.0.1.
- The 50 reference sentences give the same samples as before. Nobody has run this version on a real board yet.

## 1.0.1 (31 December 2026)

- First release.
