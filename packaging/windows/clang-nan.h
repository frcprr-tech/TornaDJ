// Con clang-cl, el NAN de la biblioteca de Microsoft no es constexpr y HarfBuzz (dentro de JUCE) lo necesita.
#pragma once
#include <math.h>
#undef NAN
#define NAN __builtin_nanf ("")
