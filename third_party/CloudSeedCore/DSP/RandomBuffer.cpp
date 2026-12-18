/*
Copyright (c) 2024 Ghost Note Engineering Ltd. MIT License (see LICENSE).
Patched for syntkiestra: no heap allocation.
*/
#include <climits>
#include "RandomBuffer.h"
#include "LcgRandom.h"

namespace Cloudseed
{
	void RandomBuffer::Generate(uint64_t seed, int count, float* output)
	{
		LcgRandom rand(seed);
		for (int i = 0; i < count; i++)
		{
			unsigned int val = rand.NextUInt();
			output[i] = val / (float)UINT_MAX;
		}
	}

	void RandomBuffer::Generate(uint64_t seed, int count, float crossSeed, float* output)
	{
		LcgRandom randA(seed);
		LcgRandom randB(~seed);
		for (int i = 0; i < count; i++)
		{
			float a = randA.NextUInt() / (float)UINT_MAX;
			float b = randB.NextUInt() / (float)UINT_MAX;
			output[i] = a * (1 - crossSeed) + b * crossSeed;
		}
	}
}
