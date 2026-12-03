#ifndef GQRX_TEST_CHECK_H
#define GQRX_TEST_CHECK_H

#include <cstdlib>
#include <iostream>

#define TEST_CHECK(expression)                                                     \
    do                                                                             \
    {                                                                              \
        if (!(expression))                                                         \
        {                                                                          \
            std::cerr << "TEST_CHECK failed: " #expression << " at " << __FILE__  \
                      << ':' << __LINE__ << std::endl;                             \
            std::exit(EXIT_FAILURE);                                               \
        }                                                                          \
    } while (false)

#endif
