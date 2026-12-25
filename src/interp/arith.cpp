#include <arith.h>

#include <algorithm>

namespace f77i {

Complex<float> pow_complex(Complex<float> x, Complex<float> y) {
  __extension__ typedef float _Complex C;
  C z = __builtin_cpowf(s::bit_cast<C>(x), s::bit_cast<C>(y));
  return s::bit_cast<Complex<float>>(z);
}

Complex<double> pow_complex(Complex<double> x, Complex<double> y) {
  __extension__ typedef double _Complex C;
  C z = __builtin_cpow(s::bit_cast<C>(x), s::bit_cast<C>(y));
  return s::bit_cast<Complex<double>>(z);
}

int compare_text(s::string_view a, s::string_view b) {
  s::size_t common = s::min(a.size(), b.size());
  if (int c = s::memcmp(a.data(), b.data(), common); c != 0)
    return c < 0 ? -1 : 1;
  bool a_longer = a.size() > common;
  for (char c : (a_longer ? a : b).substr(common))
    if (c != ' ')
      return (static_cast<unsigned char>(c) > ' ') == a_longer ? 1 : -1;
  return 0;
}

s::string_view without_blanks(s::string_view text) {
  while (text.ends_with(' '))
    text.remove_suffix(1);
  return text;
}

} // namespace f77i
