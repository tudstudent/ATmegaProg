/*
  test_main.cpp
  Entry point for the host unit test binaries (one per frontend variant).
*/

#include "config.h"
#include "test_runner.h"

int main(int argc, char** argv) {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  return testRunAll(argc, argv, "host_tests [shield]");
#else
  return testRunAll(argc, argv, "host_tests [bare_atmega64a]");
#endif
}
