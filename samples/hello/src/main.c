/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/kernel.h>
#include <kanti.h>

/* Called with each block of sound. Send it to your I2S or DAC driver here. */
static int play(const int16_t *pcm, size_t samples, void *user)
{
	ARG_UNUSED(pcm);
	*(size_t *)user += samples;
	return 0;
}

int main(void)
{
	size_t total = 0;
	int64_t start = k_uptime_get();
	kanti_result r = kanti_stream("Hello from Zephyr.", KANTI_SEED, play, &total);

	if (r.status != KANTI_OK) {
		printk("Kanti stopped with status %d\n", r.status);
		return 0;
	}
	printk("Kanti made %u samples at %u Hz in %u ms\n", (unsigned int)total,
	       KANTI_SAMPLE_RATE, (unsigned int)(k_uptime_get() - start));
	return 0;
}
