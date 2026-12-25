#ifndef F77INTERPRET_INTERP_RANDOM_STATE_H
#define F77INTERPRET_INTERP_RANDOM_STATE_H

#include <cstdint>

#include <span>

#include <alias.h>
#include <native_env.h>

namespace f77i {

// The generator of RANDOM_NUMBER (ADR-058): xoshiro256**, with the seeds and
// the values of libgfortran 16. Without a seed it starts at another place in
// each run.
struct RandomState {
  // of RANDOM_SEED, INTEGER*4
  static constexpr s::int64_t SEED_SIZE = 8;

  s::uint64_t next();
  // RANDOM_SEED with PUT= and GET=
  void put_seed(const Target& seed);
  void get_seed(const Target& seed);
  // where RANDOM_INIT(.TRUE., ...) starts
  void restart();
  // a new place, unknown to the program
  void randomize();

private:
  static constexpr int WORDS = 4;

  s::uint64_t mState[WORDS] = {};
  bool mStarted = false;
};

// RANDOM_NUMBER and RANDOM_INIT
void fill_random(NativeEnv& env, Target harvest);
void initialize_random(NativeEnv& env, bool repeatable, bool distinct);
// RANDOM_SEED with at most one of its arguments
void seed_random(NativeEnv& env, Target put, Target get);

} // namespace f77i

#endif // F77INTERPRET_INTERP_RANDOM_STATE_H
