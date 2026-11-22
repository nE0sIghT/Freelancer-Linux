#include "handle_value.h"

static int Object = FL_TEST_MODULE_VALUE;

extern "C" std::uint32_t fl_test_make()
{
    return HandleValue::Of(&Object);
}

extern "C" const int* fl_test_resolve(std::uint32_t value)
{
    return HandleValue::To<const int>(value);
}

extern "C" void fl_test_forget()
{
    HandleValue::Forget(&Object);
}
