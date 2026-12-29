// YM2151 (OPM), see ym2151.h.
//
// Algorithm and tables from ymfm:
//
// BSD 3-Clause License
//
// Copyright (c) 2021, Aaron Giles
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "ym2151.h"

#include <string.h>

#include "platform.h"

enum { EG_ATTACK, EG_DECAY, EG_SUSTAIN, EG_RELEASE };
#define EG_QUIET 0x380
#define PHASE_DYNAMIC 0xffffffffu

static const uint16_t sin_table[256] = {
	0x859,0x6c3,0x607,0x58b,0x52e,0x4e4,0x4a6,0x471,0x443,0x41a,0x3f5,0x3d3,0x3b5,0x398,0x37e,0x365,
	0x34e,0x339,0x324,0x311,0x2ff,0x2ed,0x2dc,0x2cd,0x2bd,0x2af,0x2a0,0x293,0x286,0x279,0x26d,0x261,
	0x256,0x24b,0x240,0x236,0x22c,0x222,0x218,0x20f,0x206,0x1fd,0x1f5,0x1ec,0x1e4,0x1dc,0x1d4,0x1cd,
	0x1c5,0x1be,0x1b7,0x1b0,0x1a9,0x1a2,0x19b,0x195,0x18f,0x188,0x182,0x17c,0x177,0x171,0x16b,0x166,
	0x160,0x15b,0x155,0x150,0x14b,0x146,0x141,0x13c,0x137,0x133,0x12e,0x129,0x125,0x121,0x11c,0x118,
	0x114,0x10f,0x10b,0x107,0x103,0x0ff,0x0fb,0x0f8,0x0f4,0x0f0,0x0ec,0x0e9,0x0e5,0x0e2,0x0de,0x0db,
	0x0d7,0x0d4,0x0d1,0x0cd,0x0ca,0x0c7,0x0c4,0x0c1,0x0be,0x0bb,0x0b8,0x0b5,0x0b2,0x0af,0x0ac,0x0a9,
	0x0a7,0x0a4,0x0a1,0x09f,0x09c,0x099,0x097,0x094,0x092,0x08f,0x08d,0x08a,0x088,0x086,0x083,0x081,
	0x07f,0x07d,0x07a,0x078,0x076,0x074,0x072,0x070,0x06e,0x06c,0x06a,0x068,0x066,0x064,0x062,0x060,
	0x05e,0x05c,0x05b,0x059,0x057,0x055,0x053,0x052,0x050,0x04e,0x04d,0x04b,0x04a,0x048,0x046,0x045,
	0x043,0x042,0x040,0x03f,0x03e,0x03c,0x03b,0x039,0x038,0x037,0x035,0x034,0x033,0x031,0x030,0x02f,
	0x02e,0x02d,0x02b,0x02a,0x029,0x028,0x027,0x026,0x025,0x024,0x023,0x022,0x021,0x020,0x01f,0x01e,
	0x01d,0x01c,0x01b,0x01a,0x019,0x018,0x017,0x017,0x016,0x015,0x014,0x014,0x013,0x012,0x011,0x011,
	0x010,0x00f,0x00f,0x00e,0x00d,0x00d,0x00c,0x00c,0x00b,0x00a,0x00a,0x009,0x009,0x008,0x008,0x007,
	0x007,0x007,0x006,0x006,0x005,0x005,0x005,0x004,0x004,0x004,0x003,0x003,0x003,0x002,0x002,0x002,
	0x002,0x001,0x001,0x001,0x001,0x001,0x001,0x001,0x000,0x000,0x000,0x000,0x000,0x000,0x000,0x000
};

#define X(a) (((a) | 0x400) << 2)
static const uint16_t power_table[256] = {
	X(0x3fa),X(0x3f5),X(0x3ef),X(0x3ea),X(0x3e4),X(0x3df),X(0x3da),X(0x3d4),
	X(0x3cf),X(0x3c9),X(0x3c4),X(0x3bf),X(0x3b9),X(0x3b4),X(0x3ae),X(0x3a9),
	X(0x3a4),X(0x39f),X(0x399),X(0x394),X(0x38f),X(0x38a),X(0x384),X(0x37f),
	X(0x37a),X(0x375),X(0x370),X(0x36a),X(0x365),X(0x360),X(0x35b),X(0x356),
	X(0x351),X(0x34c),X(0x347),X(0x342),X(0x33d),X(0x338),X(0x333),X(0x32e),
	X(0x329),X(0x324),X(0x31f),X(0x31a),X(0x315),X(0x310),X(0x30b),X(0x306),
	X(0x302),X(0x2fd),X(0x2f8),X(0x2f3),X(0x2ee),X(0x2e9),X(0x2e5),X(0x2e0),
	X(0x2db),X(0x2d6),X(0x2d2),X(0x2cd),X(0x2c8),X(0x2c4),X(0x2bf),X(0x2ba),
	X(0x2b5),X(0x2b1),X(0x2ac),X(0x2a8),X(0x2a3),X(0x29e),X(0x29a),X(0x295),
	X(0x291),X(0x28c),X(0x288),X(0x283),X(0x27f),X(0x27a),X(0x276),X(0x271),
	X(0x26d),X(0x268),X(0x264),X(0x25f),X(0x25b),X(0x257),X(0x252),X(0x24e),
	X(0x249),X(0x245),X(0x241),X(0x23c),X(0x238),X(0x234),X(0x230),X(0x22b),
	X(0x227),X(0x223),X(0x21e),X(0x21a),X(0x216),X(0x212),X(0x20e),X(0x209),
	X(0x205),X(0x201),X(0x1fd),X(0x1f9),X(0x1f5),X(0x1f0),X(0x1ec),X(0x1e8),
	X(0x1e4),X(0x1e0),X(0x1dc),X(0x1d8),X(0x1d4),X(0x1d0),X(0x1cc),X(0x1c8),
	X(0x1c4),X(0x1c0),X(0x1bc),X(0x1b8),X(0x1b4),X(0x1b0),X(0x1ac),X(0x1a8),
	X(0x1a4),X(0x1a0),X(0x19c),X(0x199),X(0x195),X(0x191),X(0x18d),X(0x189),
	X(0x185),X(0x181),X(0x17e),X(0x17a),X(0x176),X(0x172),X(0x16f),X(0x16b),
	X(0x167),X(0x163),X(0x160),X(0x15c),X(0x158),X(0x154),X(0x151),X(0x14d),
	X(0x149),X(0x146),X(0x142),X(0x13e),X(0x13b),X(0x137),X(0x134),X(0x130),
	X(0x12c),X(0x129),X(0x125),X(0x122),X(0x11e),X(0x11b),X(0x117),X(0x114),
	X(0x110),X(0x10c),X(0x109),X(0x106),X(0x102),X(0x0ff),X(0x0fb),X(0x0f8),
	X(0x0f4),X(0x0f1),X(0x0ed),X(0x0ea),X(0x0e7),X(0x0e3),X(0x0e0),X(0x0dc),
	X(0x0d9),X(0x0d6),X(0x0d2),X(0x0cf),X(0x0cc),X(0x0c8),X(0x0c5),X(0x0c2),
	X(0x0be),X(0x0bb),X(0x0b8),X(0x0b5),X(0x0b1),X(0x0ae),X(0x0ab),X(0x0a8),
	X(0x0a4),X(0x0a1),X(0x09e),X(0x09b),X(0x098),X(0x094),X(0x091),X(0x08e),
	X(0x08b),X(0x088),X(0x085),X(0x082),X(0x07e),X(0x07b),X(0x078),X(0x075),
	X(0x072),X(0x06f),X(0x06c),X(0x069),X(0x066),X(0x063),X(0x060),X(0x05d),
	X(0x05a),X(0x057),X(0x054),X(0x051),X(0x04e),X(0x04b),X(0x048),X(0x045),
	X(0x042),X(0x03f),X(0x03c),X(0x039),X(0x036),X(0x033),X(0x030),X(0x02d),
	X(0x02a),X(0x028),X(0x025),X(0x022),X(0x01f),X(0x01c),X(0x019),X(0x016),
	X(0x014),X(0x011),X(0x00e),X(0x00b),X(0x008),X(0x006),X(0x003),X(0x000)
};
#undef X

static const uint32_t increment_table[64] = {
	0x00000000, 0x00000000, 0x10101010, 0x10101010,
	0x10101010, 0x10101010, 0x11101110, 0x11101110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x10101010, 0x10111010, 0x11101110, 0x11111110,
	0x11111111, 0x21112111, 0x21212121, 0x22212221,
	0x22222222, 0x42224222, 0x42424242, 0x44424442,
	0x44444444, 0x84448444, 0x84848484, 0x88848884,
	0x88888888, 0x88888888, 0x88888888, 0x88888888
};

static const uint8_t detune_table[32][4] = {
	{ 0,  0,  1,  2 },  { 0,  0,  1,  2 },  { 0,  0,  1,  2 },  { 0,  0,  1,  2 },
	{ 0,  1,  2,  2 },  { 0,  1,  2,  3 },  { 0,  1,  2,  3 },  { 0,  1,  2,  3 },
	{ 0,  1,  2,  4 },  { 0,  1,  3,  4 },  { 0,  1,  3,  4 },  { 0,  1,  3,  5 },
	{ 0,  2,  4,  5 },  { 0,  2,  4,  6 },  { 0,  2,  4,  6 },  { 0,  2,  5,  7 },
	{ 0,  2,  5,  8 },  { 0,  3,  6,  8 },  { 0,  3,  6,  9 },  { 0,  3,  7, 10 },
	{ 0,  4,  8, 11 },  { 0,  4,  8, 12 },  { 0,  4,  9, 13 },  { 0,  5, 10, 14 },
	{ 0,  5, 11, 16 },  { 0,  6, 12, 17 },  { 0,  6, 13, 19 },  { 0,  7, 14, 20 },
	{ 0,  8, 16, 22 },  { 0,  8, 16, 22 },  { 0,  8, 16, 22 },  { 0,  8, 16, 22 }
};

static const uint32_t phase_step_table[12 * 64] = {
	41568,41600,41632,41664,41696,41728,41760,41792,41856,41888,41920,41952,42016,42048,42080,42112,
	42176,42208,42240,42272,42304,42336,42368,42400,42464,42496,42528,42560,42624,42656,42688,42720,
	42784,42816,42848,42880,42912,42944,42976,43008,43072,43104,43136,43168,43232,43264,43296,43328,
	43392,43424,43456,43488,43552,43584,43616,43648,43712,43744,43776,43808,43872,43904,43936,43968,
	44032,44064,44096,44128,44192,44224,44256,44288,44352,44384,44416,44448,44512,44544,44576,44608,
	44672,44704,44736,44768,44832,44864,44896,44928,44992,45024,45056,45088,45152,45184,45216,45248,
	45312,45344,45376,45408,45472,45504,45536,45568,45632,45664,45728,45760,45792,45824,45888,45920,
	45984,46016,46048,46080,46144,46176,46208,46240,46304,46336,46368,46400,46464,46496,46528,46560,
	46656,46688,46720,46752,46816,46848,46880,46912,46976,47008,47072,47104,47136,47168,47232,47264,
	47328,47360,47392,47424,47488,47520,47552,47584,47648,47680,47744,47776,47808,47840,47904,47936,
	48032,48064,48096,48128,48192,48224,48288,48320,48384,48416,48448,48480,48544,48576,48640,48672,
	48736,48768,48800,48832,48896,48928,48992,49024,49088,49120,49152,49184,49248,49280,49344,49376,
	49440,49472,49504,49536,49600,49632,49696,49728,49792,49824,49856,49888,49952,49984,50048,50080,
	50144,50176,50208,50240,50304,50336,50400,50432,50496,50528,50560,50592,50656,50688,50752,50784,
	50880,50912,50944,50976,51040,51072,51136,51168,51232,51264,51328,51360,51424,51456,51488,51520,
	51616,51648,51680,51712,51776,51808,51872,51904,51968,52000,52064,52096,52160,52192,52224,52256,
	52384,52416,52448,52480,52544,52576,52640,52672,52736,52768,52832,52864,52928,52960,52992,53024,
	53120,53152,53216,53248,53312,53344,53408,53440,53504,53536,53600,53632,53696,53728,53792,53824,
	53920,53952,54016,54048,54112,54144,54208,54240,54304,54336,54400,54432,54496,54528,54592,54624,
	54688,54720,54784,54816,54880,54912,54976,55008,55072,55104,55168,55200,55264,55296,55360,55392,
	55488,55520,55584,55616,55680,55712,55776,55808,55872,55936,55968,56032,56064,56128,56160,56224,
	56288,56320,56384,56416,56480,56512,56576,56608,56672,56736,56768,56832,56864,56928,56960,57024,
	57120,57152,57216,57248,57312,57376,57408,57472,57536,57568,57632,57664,57728,57792,57824,57888,
	57952,57984,58048,58080,58144,58208,58240,58304,58368,58400,58464,58496,58560,58624,58656,58720,
	58784,58816,58880,58912,58976,59040,59072,59136,59200,59232,59296,59328,59392,59456,59488,59552,
	59648,59680,59744,59776,59840,59904,59936,60000,60064,60128,60160,60224,60288,60320,60384,60416,
	60512,60544,60608,60640,60704,60768,60800,60864,60928,60992,61024,61088,61152,61184,61248,61280,
	61376,61408,61472,61536,61600,61632,61696,61760,61824,61856,61920,61984,62048,62080,62144,62208,
	62272,62304,62368,62432,62496,62528,62592,62656,62720,62752,62816,62880,62944,62976,63040,63104,
	63200,63232,63296,63360,63424,63456,63520,63584,63648,63680,63744,63808,63872,63904,63968,64032,
	64096,64128,64192,64256,64320,64352,64416,64480,64544,64608,64672,64704,64768,64832,64896,64928,
	65024,65056,65120,65184,65248,65312,65376,65408,65504,65536,65600,65664,65728,65792,65856,65888,
	65984,66016,66080,66144,66208,66272,66336,66368,66464,66496,66560,66624,66688,66752,66816,66848,
	66944,66976,67040,67104,67168,67232,67296,67328,67424,67456,67520,67584,67648,67712,67776,67808,
	67904,67936,68000,68064,68128,68192,68256,68288,68384,68448,68512,68544,68640,68672,68736,68800,
	68896,68928,68992,69056,69120,69184,69248,69280,69376,69440,69504,69536,69632,69664,69728,69792,
	69920,69952,70016,70080,70144,70208,70272,70304,70400,70464,70528,70560,70656,70688,70752,70816,
	70912,70976,71040,71104,71136,71232,71264,71360,71424,71488,71552,71616,71648,71744,71776,71872,
	71968,72032,72096,72160,72192,72288,72320,72416,72480,72544,72608,72672,72704,72800,72832,72928,
	72992,73056,73120,73184,73216,73312,73344,73440,73504,73568,73632,73696,73728,73824,73856,73952,
	74080,74144,74208,74272,74304,74400,74432,74528,74592,74656,74720,74784,74816,74912,74944,75040,
	75136,75200,75264,75328,75360,75456,75488,75584,75648,75712,75776,75840,75872,75968,76000,76096,
	76224,76288,76352,76416,76448,76544,76576,76672,76736,76800,76864,76928,77024,77120,77152,77248,
	77344,77408,77472,77536,77568,77664,77696,77792,77856,77920,77984,78048,78144,78240,78272,78368,
	78464,78528,78592,78656,78688,78784,78816,78912,78976,79040,79104,79168,79264,79360,79392,79488,
	79616,79680,79744,79808,79840,79936,79968,80064,80128,80192,80256,80320,80416,80512,80544,80640,
	80768,80832,80896,80960,80992,81088,81120,81216,81280,81344,81408,81472,81568,81664,81696,81792,
	81952,82016,82080,82144,82176,82272,82304,82400,82464,82528,82592,82656,82752,82848,82880,82976
};

// operator register offsets of channel ch's four operators, in algorithm order (O1..O4)
static const uint8_t op_order[4] = {0, 16, 8, 24};

// algorithm routing: op2 input, op3 input, op4 input (index into opout), op1/op2/op3 to output
#define ALG(o2, o3, o4, a, b, cc) ((o2) | ((o3) << 1) | ((o4) << 4) | ((a) << 7) | ((b) << 8) | ((cc) << 9))
static const uint16_t algorithms[8] = {
	ALG(1, 2, 3, 0, 0, 0), ALG(0, 5, 3, 0, 0, 0), ALG(0, 2, 6, 0, 0, 0), ALG(1, 0, 7, 0, 0, 0),
	ALG(1, 0, 3, 0, 1, 0), ALG(1, 1, 1, 0, 1, 1), ALG(1, 0, 0, 0, 1, 1), ALG(0, 0, 0, 1, 1, 1),
};
#undef ALG

static inline uint32_t waveform(uint32_t index) {
	uint32_t i = index;
	if (i & 0x100)
		i = ~i;
	return sin_table[i & 0xff] | ((index & 0x200) << 6);
}

static inline uint32_t att_to_volume(uint32_t input) {
	return power_table[input & 0xff] >> (input >> 8);
}

static uint32_t key_code_to_phase_step(uint32_t block_freq, int32_t delta) {
	uint32_t block = (block_freq >> 10) & 7;
	uint32_t adjusted_code = ((block_freq >> 6) & 15) - ((block_freq >> 8) & 3);
	int32_t eff_freq = (int32_t)((adjusted_code << 6) | (block_freq & 0x3f));
	eff_freq += delta;
	if ((uint32_t)eff_freq >= 768) {
		if (eff_freq < 0) {
			eff_freq += 768;
			if (block-- == 0)
				return phase_step_table[0] >> 7;
		} else {
			eff_freq -= 768;
			if (eff_freq >= 768)
				block++, eff_freq -= 768;
			if (block++ >= 7)
				return phase_step_table[767];
		}
	}
	return phase_step_table[eff_freq] >> (block ^ 7);
}

static inline uint32_t effective_rate(uint32_t rawrate, uint32_t ksr) {
	if (rawrate == 0)
		return 0;
	uint32_t r = rawrate + ksr;
	return r > 63 ? 63 : r;
}

static uint32_t compute_phase_step(ym2151_t *y, int ch, int opoffs, const ym_op_t *o, int32_t lfo_raw_pm) {
	static const int16_t dt2_delta[4] = {0, (600 * 64 + 50) / 100, (781 * 64 + 50) / 100, (950 * 64 + 50) / 100};
	int32_t delta = dt2_delta[y->regs[0xc0 + opoffs] >> 6];
	uint32_t pms = (y->regs[0x38 + ch] >> 4) & 7;
	if (pms) {
		if (pms < 6)
			delta += lfo_raw_pm >> (6 - pms);
		else
			delta += (int32_t)((uint32_t)lfo_raw_pm << (pms - 5));
	}
	uint32_t step = key_code_to_phase_step(o->block_freq, delta);
	step += (uint32_t)(int32_t)o->detune;
	return (step * o->multiple) >> 1;
}

static void start_attack(ym_op_t *o) {
	if (o->env_state == EG_ATTACK)
		return;
	o->env_state = EG_ATTACK;
	o->phase = 0;
	if (o->eg_rate[EG_ATTACK] >= 62)
		o->env_att = 0;
}

static void start_release(ym_op_t *o) {
	if (o->env_state >= EG_RELEASE)
		return;
	o->env_state = EG_RELEASE;
}

// ymfm's prepare(): refresh the cached register data and apply key on / off
static void prepare(ym2151_t *y) {
	uint8_t *r = y->regs;
	for (int ch = 0; ch < 8; ch++) {
		uint32_t block_freq = ((uint32_t)(r[0x28 + ch] & 0x7f) << 6) | ((r[0x30 + ch] >> 2) & 0x3f);
		uint32_t keycode = (block_freq >> 8) & 0x1f;
		int dynamic = (r[0x1a] & 0x7f) && ((r[0x38 + ch] >> 4) & 7);
		for (int k = 0; k < 4; k++) {
			int opoffs = ch + op_order[k];
			ym_op_t *o = &y->op[opoffs];
			o->block_freq = (uint16_t)block_freq;
			uint32_t dt = (r[0x40 + opoffs] >> 4) & 7;
			int32_t adj = detune_table[keycode][dt & 3];
			o->detune = (int8_t)((dt & 4) ? -adj : adj);
			o->multiple = (uint8_t)((r[0x40 + opoffs] & 15) * 2);
			if (!o->multiple)
				o->multiple = 1;
			o->phase_step = dynamic ? PHASE_DYNAMIC : compute_phase_step(y, ch, opoffs, o, 0);
			o->total_level = (uint16_t)((r[0x60 + opoffs] & 0x7f) << 3);
			uint32_t sl = r[0xe0 + opoffs] >> 4;
			sl |= (sl + 1) & 0x10;
			o->eg_sustain = (uint16_t)(sl << 5);
			uint32_t ksrval = keycode >> ((r[0x80 + opoffs] >> 6) ^ 3);
			o->eg_rate[EG_ATTACK] = (uint8_t)effective_rate((r[0x80 + opoffs] & 0x1f) * 2, ksrval);
			o->eg_rate[EG_DECAY] = (uint8_t)effective_rate((r[0xa0 + opoffs] & 0x1f) * 2, ksrval);
			o->eg_rate[EG_SUSTAIN] = (uint8_t)effective_rate((r[0xc0 + opoffs] & 0x1f) * 2, ksrval);
			o->eg_rate[EG_RELEASE] = (uint8_t)effective_rate((r[0xe0 + opoffs] & 0x0f) * 4 + 2, ksrval);
			uint8_t keystate = o->keyon_live != 0;
			if (keystate != o->key_state) {
				o->key_state = keystate;
				if (keystate)
					start_attack(o);
				else
					start_release(o);
			}
			o->keyon_live &= (uint8_t)~2;       // CSM key on lasts one prepare
		}
	}
}

static inline void clock_envelope(ym_op_t *o, uint32_t env_counter) {
	if (o->env_state == EG_ATTACK && o->env_att == 0)
		o->env_state = EG_DECAY;
	if (o->env_state == EG_DECAY && o->env_att >= o->eg_sustain)
		o->env_state = EG_SUSTAIN;
	uint32_t rate = o->eg_rate[o->env_state];
	uint32_t rate_shift = rate >> 2;
	env_counter <<= rate_shift;
	if (env_counter & 0x7ff)
		return;
	uint32_t relevant = (env_counter >> (rate_shift <= 11 ? 11 : rate_shift)) & 7;
	uint32_t inc = (increment_table[rate] >> (4 * relevant)) & 15;
	if (o->env_state == EG_ATTACK) {
		if (rate < 62)
			o->env_att = (uint16_t)(o->env_att + ((int32_t)(~(uint32_t)o->env_att) * (int32_t)inc >> 4));
	} else {
		uint32_t a = o->env_att + inc;
		o->env_att = (uint16_t)(a >= 0x400 ? 0x3ff : a);
	}
}

static int32_t clock_noise_and_lfo(ym2151_t *y) {
	uint32_t freq = (y->regs[0x0f] & 0x1f) ^ 0x1f;
	for (int rep = 0; rep < 2; rep++) {
		y->noise_lfsr <<= 1;
		y->noise_lfsr |= ((y->noise_lfsr >> 17) ^ (y->noise_lfsr >> 14) ^ 1) & 1;
		if (y->noise_counter++ >= freq) {
			y->noise_counter = 0;
			y->noise_state = (y->noise_lfsr >> 17) & 1;
		}
	}
	uint32_t rate = y->regs[0x18];
	y->lfo_counter += (0x10 | (rate & 15)) << (rate >> 4);
	if (y->regs[0x01] & 2)
		y->lfo_counter = 0;
	uint32_t lfo = (y->lfo_counter >> 22) & 0xff;
	uint8_t lfo_noise = (uint8_t)(y->noise_lfsr >> 17);
	y->lfo_wave[3][(lfo + 1) & 0xff][0] = lfo_noise;
	y->lfo_wave[3][(lfo + 1) & 0xff][1] = lfo_noise;
	const uint8_t *w = y->lfo_wave[y->regs[0x1b] & 3][lfo];
	y->lfo_am = (uint8_t)((w[0] * (uint32_t)(y->regs[0x19] & 0x7f)) >> 7);
	return ((int32_t)(int8_t)w[1] * (int32_t)(y->regs[0x1a] & 0x7f)) >> 7;
}

// two native samples of envelopes, phases, LFO and noise (one output sample):
// the shared counters step twice, each operator is visited once
static void PLATFORM_HOT(clock_native2)(ym2151_t *y) {
	if (y->dirty) {
		prepare(y);
		y->dirty = 0;
	}
	uint32_t ticks[2];
	int nt = 0;
	int32_t pm = 0;
	for (int k = 0; k < 2; k++) {
		if (((++y->env_counter) & 3) == 3)
			y->env_counter += 1;
		pm = clock_noise_and_lfo(y);
		if ((y->env_counter & 3) == 0)
			ticks[nt++] = y->env_counter >> 2;
	}
	y->lfo_raw_pm = pm;
	for (int i = 0; i < 32; i++) {
		ym_op_t *o = &y->op[i];
		for (int t = 0; t < nt; t++)
			clock_envelope(o, ticks[t]);
		uint32_t step = o->phase_step;
		if (step == PHASE_DYNAMIC)
			step = compute_phase_step(y, i & 7, i, o, pm);
		o->phase += 2 * step;
	}
}

static inline int32_t op_volume(const ym2151_t *y, const ym_op_t *o, int opoffs, uint32_t phase, uint32_t am_offset) {
	if (o->env_att > EG_QUIET)
		return 0;
	uint32_t s = waveform(phase & 0x3ff);
	uint32_t env = o->env_att;
	if (y->regs[0xa0 + opoffs] & 0x80)
		env += am_offset;
	env += o->total_level;
	if (env > 0x3ff)
		env = 0x3ff;
	int32_t r = (int32_t)att_to_volume((s & 0x7fff) + (env << 2));
	return (s & 0x8000) ? -r : r;
}

static inline int32_t noise_volume(const ym2151_t *y, const ym_op_t *o, int opoffs, uint32_t am_offset) {
	uint32_t env = o->env_att;
	if (y->regs[0xa0 + opoffs] & 0x80)
		env += am_offset;
	env += o->total_level;
	if (env > 0x3ff)
		env = 0x3ff;
	int32_t r = (int32_t)((env ^ 0x3ff) << 1);
	return (y->noise_state & 1) ? -r : r;
}

static inline int32_t clamp16(int32_t v) {
	return v < -32768 ? -32768 : v > 32767 ? 32767 : v;
}

static void channel_output(ym2151_t *y, int ch, int32_t *l, int32_t *r) {
	uint8_t con = y->regs[0x20 + ch];
	const ym_op_t *o1 = &y->op[ch], *o2 = &y->op[ch + 16], *o3 = &y->op[ch + 8], *o4 = &y->op[ch + 24];
	uint32_t ams = y->regs[0x38 + ch] & 3;
	uint32_t am_offset = ams ? (uint32_t)y->lfo_am << (ams - 1) : 0;
	int32_t opmod = 0;
	uint32_t fb = (con >> 3) & 7;
	if (fb)
		opmod = (y->fb[ch][0] + y->fb[ch][1]) >> (10 - fb);
	int32_t op1 = op_volume(y, o1, ch, (o1->phase >> 10) + (uint32_t)opmod, am_offset);
	y->fb_in[ch] = (int16_t)op1;
	if (!(con & 0xc0))
		return;
	uint32_t alg = algorithms[con & 7];
	int32_t opout[8];
	opout[0] = 0;
	opout[1] = op1;
	opmod = opout[alg & 1] >> 1;
	opout[2] = op_volume(y, o2, ch + 16, (o2->phase >> 10) + (uint32_t)opmod, am_offset);
	opout[5] = opout[1] + opout[2];
	opmod = opout[(alg >> 1) & 7] >> 1;
	opout[3] = op_volume(y, o3, ch + 8, (o3->phase >> 10) + (uint32_t)opmod, am_offset);
	opout[6] = opout[1] + opout[3];
	opout[7] = opout[2] + opout[3];
	int32_t result;
	if ((y->regs[0x0f] & 0x80) && ch == 7) {
		result = noise_volume(y, o4, ch + 24, am_offset);
	} else {
		opmod = opout[(alg >> 4) & 7] >> 1;
		result = op_volume(y, o4, ch + 24, (o4->phase >> 10) + (uint32_t)opmod, am_offset);
	}
	if (alg & 0x080) result = clamp16(result + opout[1]);
	if (alg & 0x100) result = clamp16(result + opout[2]);
	if (alg & 0x200) result = clamp16(result + opout[3]);
	if (con & 0x40) *l += result;
	if (con & 0x80) *r += result;
}

void ym2151_init(ym2151_t *y) {
	memset(y, 0, sizeof *y);
	for (int i = 0; i < 256; i++) {
		uint8_t am = (uint8_t)(i ^ 0xff), pm = (uint8_t)i;
		y->lfo_wave[0][i][0] = am;
		y->lfo_wave[0][i][1] = pm;
		am = (i & 0x80) ? 0 : 0xff;
		pm = am ^ 0x80;
		y->lfo_wave[1][i][0] = am;
		y->lfo_wave[1][i][1] = pm;
		am = (i & 0x80) ? (uint8_t)(i << 1) : (uint8_t)((i ^ 0xff) << 1);
		pm = (i & 0x40) ? am : (uint8_t)~am;
		y->lfo_wave[2][i][0] = am;
		y->lfo_wave[2][i][1] = pm;
	}
	for (int i = 0x20; i < 0x28; i++)
		y->regs[i] = 0xc0;
	for (int i = 0; i < 32; i++) {
		y->op[i].env_att = 0x3ff;
		y->op[i].env_state = EG_RELEASE;
	}
	y->noise_lfsr = 1;
	y->dirty = 1;
}

static void update_timer(ym2151_t *y, int t, int enable) {
	if (enable && !y->timer_running[t]) {
		uint32_t period = t == 0 ? 1024u - (((uint32_t)y->regs[0x10] << 2) | (y->regs[0x11] & 3))
		                         : 16u * (256u - y->regs[0x12]);
		y->timer_left[t] += (int32_t)(period << 16);
		if (y->timer_left[t] <= 0)
			y->timer_left[t] = (int32_t)(period << 16);
		y->timer_running[t] = 1;
	} else if (!enable) {
		y->timer_running[t] = 0;
		y->timer_left[t] = 0;
	}
}

static void check_irq(ym2151_t *y) {
	y->irq = (y->status & 3) != 0;
}

void ym2151_write(ym2151_t *y, int a0, uint8_t v) {
	if (!(a0 & 1)) {
		y->address = v;
		return;
	}
	uint8_t a = y->address;
	if (a == 0x14) {                                // timers / CSM
		y->regs[0x14] = v;
		if (v & 0x10) y->status &= ~1;
		if (v & 0x20) y->status &= ~2;
		check_irq(y);
		update_timer(y, 1, v & 2);
		update_timer(y, 0, v & 1);
		y->dirty = 1;
		return;
	}
	if (a == 0x19)
		y->regs[0x19 + (v >> 7)] = v;
	else if (a != 0x1a)
		y->regs[a] = v;
	if (a == 0x08) {                                // key on / off
		int ch = v & 7;
		for (int k = 0; k < 4; k++) {
			ym_op_t *o = &y->op[ch + op_order[k]];
			o->keyon_live = (uint8_t)((o->keyon_live & ~1) | ((v >> (3 + k)) & 1));
		}
	}
	y->dirty = 1;
}

uint8_t ym2151_status(ym2151_t *y) {
	return y->status & 3;
}

int ym2151_timers(ym2151_t *y, int32_t samples_q16) {
	for (int t = 0; t < 2; t++) {
		if (!y->timer_running[t])
			continue;
		y->timer_left[t] -= samples_q16;
		while (y->timer_left[t] <= 0) {
			if (t == 0 && (y->regs[0x14] & 4))
				y->status |= 1;
			if (t == 1 && (y->regs[0x14] & 8))
				y->status |= 2;
			if (t == 0 && (y->regs[0x14] & 0x80)) {   // CSM: key on all channels
				for (int i = 0; i < 32; i++)
					y->op[i].keyon_live |= 2;
				y->dirty = 1;
			}
			uint32_t period = t == 0 ? 1024u - (((uint32_t)y->regs[0x10] << 2) | (y->regs[0x11] & 3))
			                         : 16u * (256u - y->regs[0x12]);
			y->timer_left[t] += (int32_t)(period << 16);
		}
	}
	check_irq(y);
	return y->irq;
}

void PLATFORM_HOT(ym2151_render)(ym2151_t *y, int32_t *out, int n) {
	for (int i = 0; i < n; i++) {
		clock_native2(y);
		int32_t l = 0, r = 0;
		for (int ch = 0; ch < 8; ch++) {
			y->fb[ch][0] = y->fb[ch][1];
			y->fb[ch][1] = y->fb_in[ch];
			channel_output(y, ch, &l, &r);
		}
		out[2 * i] += clamp16(l);
		out[2 * i + 1] += clamp16(r);
		y->total_samples += 2;
	}
}
