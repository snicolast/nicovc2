/* vcop2_headless: the game without window or SDL, for the tests. It runs a number of
 * instructions with scripted inputs and writes state, pictures and sound to files (machine.h
 * lists the options). */
#include <cstdio>
#include <string>
#include "machine.h"

int main(int argc, char **argv)
{
  static Machine m;
  for (int i = 1; i < argc; i++)
    if (m.option(argc, argv, i) < 0) return 1;
  std::string error;
  if (!m.start(error)) { printf("%s\n", error.c_str()); return 1; }
  m.run();
  return 0;
}
