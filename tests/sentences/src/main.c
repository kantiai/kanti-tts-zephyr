/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/ztest.h>
#include <kanti.h>

static const struct {
	const char *text;
	uint32_t samples, hash;
} table[] = {
#include "table.h"
};

struct sum {
	uint32_t samples, hash;
};

static int add(const int16_t *pcm, size_t n, void *user)
{
	struct sum *s = user;
	const uint8_t *b = (const uint8_t *)pcm;

	for (size_t i = 0; i < n * 2; i++) {
		s->hash = (s->hash ^ b[i]) * 16777619u;
	}
	s->samples += n;
	return 0;
}

static int refuse(const int16_t *pcm, size_t n, void *user)
{
	return 1;
}

ZTEST(kanti, test_sentences)
{
	zassert_equal(ARRAY_SIZE(table), 50);
	for (size_t i = 0; i < ARRAY_SIZE(table); i++) {
		struct sum s = {0, 2166136261u};
		kanti_result r = kanti_stream(table[i].text, KANTI_SEED, add, &s);

		zassert_equal(r.status, KANTI_OK, "sentence %u", (unsigned int)i + 1);
		zassert_equal(s.samples, table[i].samples, "sentence %u", (unsigned int)i + 1);
		zassert_equal(s.hash, table[i].hash, "sentence %u", (unsigned int)i + 1);
	}
	TC_PRINT("50 of 50 sentences matched\n");
}

ZTEST(kanti, test_errors)
{
	zassert_equal(kanti_stream("", KANTI_SEED, add, NULL).status, KANTI_EMPTY);
	zassert_equal(kanti_stream("Hi.", KANTI_SEED, NULL, NULL).status, KANTI_INVALID);
	zassert_equal(kanti_stream("Hi.", KANTI_SEED, refuse, NULL).status, KANTI_SINK_ERROR);
}

ZTEST_SUITE(kanti, NULL, NULL, NULL, NULL, NULL);
