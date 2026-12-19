#ifndef SELFTEST_H
#define SELFTEST_H

// runs the network on the golden int8 inputs (part A) and MFCC + network on
// the stored "stop" clip (part B). returns 1 if everything passed
int selftest_run(void);

#endif
