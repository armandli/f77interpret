#include <random_state.h>

#include <algorithm>
#include <bit>
#include <random>

#include <arith.h>
#include <system_state.h>

namespace f77i {

namespace {

// A seed is the state, last word first, with these bits turned over, so that
// a seed of few bits is a state of many.
constexpr s::uint64_t KEYS[] = {
  0xbd0c5b6e50c2df49, 0xd46061cd46e1df38, 0xbb4f4d4ed6103544,
  0x114a583d0756ad39,
};
// of RANDOM_INIT(.TRUE., ...), as GET= shows it
constexpr s::int32_t START_SEED[] = {
  516270050, 1116796470, 991196510, 1009093791, 1160984978, 638108604,
  157974310, 784440478,
};

} // namespace

s::uint64_t RandomState::next() {
  if (not mStarted) randomize();
  s::uint64_t* s = mState;
  s::uint64_t result = s::rotl(s[1] * 5, 7) * 9;
  s::uint64_t shifted = s[1] << 17;
  s[2] ^= s[0];
  s[3] ^= s[1];
  s[1] ^= s[2];
  s[0] ^= s[3];
  s[2] ^= shifted;
  s[3] = s::rotl(s[3], 45);
  return result;
}

void RandomState::put_seed(const Target& seed) {
  for (s::int64_t i = 0; i < WORDS; ++i) {
    auto high = static_cast<s::uint32_t>(seed.integer(2 * i));
    auto low = static_cast<s::uint32_t>(seed.integer(2 * i + 1));
    mState[WORDS - 1 - i] = s::uint64_t{high} << 32 | low;
  }
  for (int i = 0; i < WORDS; ++i)
    mState[i] ^= KEYS[i];
  mStarted = true;
}

void RandomState::get_seed(const Target& seed) {
  if (not mStarted) randomize();
  for (s::int64_t i = 0; i < WORDS; ++i) {
    s::uint64_t word = mState[WORDS - 1 - i] ^ KEYS[WORDS - 1 - i];
    seed.set_integer(static_cast<s::int32_t>(word >> 32), 2 * i);
    seed.set_integer(static_cast<s::int32_t>(word), 2 * i + 1);
  }
}

void RandomState::restart() {
  s::int32_t seed[SEED_SIZE];
  s::copy(s::begin(START_SEED), s::end(START_SEED), seed);
  put_seed(Target{reinterpret_cast<unsigned char*>(seed), SEED_SIZE,
                  sizeof seed[0]});
}

void RandomState::randomize() {
  s::random_device source;
  do {
    for (s::uint64_t& word : mState)
      word = s::uint64_t{source()} << 32 | source();
  } while ((mState[0] | mState[1] | mState[2] | mState[3]) == 0);
  mStarted = true;
}

void fill_random(NativeEnv& env, Target harvest) {
  RandomState& generator = env.system->generator;
  unsigned char* to = harvest.data;
  // the bits that a value has room for
  if (harvest.size == sizeof(float))
    for (s::int64_t i = 0; i < harvest.count; ++i, to += sizeof(float))
      store_as(to, static_cast<float>(generator.next() >> 40) * 0x1p-24F);
  else
    for (s::int64_t i = 0; i < harvest.count; ++i, to += sizeof(double))
      store_as(to, static_cast<double>(generator.next() >> 11) * 0x1p-53);
}

void initialize_random(NativeEnv& env, bool repeatable, bool) {
  if (repeatable) env.system->generator.restart();
  else env.system->generator.randomize();
}

void seed_random(NativeEnv& env, Target put, Target get) {
  RandomState& generator = env.system->generator;
  if (put) generator.put_seed(put);
  else if (get) generator.get_seed(get);
  else generator.randomize();
}

} // namespace f77i
