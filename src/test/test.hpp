#pragma once
#include <rsl/reflection>

namespace test
{
    struct [[rsl_reflect(rsl::dont_serialize)]] test_struct
    {
        [[rsl_reflect(rsl::test_attribute)]] int value;
        int get_value() { return value; }
    };

    namespace test2
    {
        class [[rsl_reflect()]] test_class
        {
        public:
            test_class() = default;
            [[rsl_reflect(rsl::test_attribute)]] test_class(const test_struct& value)
                : m_value(value)
            {}

            [[rsl_reflect(rsl::test_attribute)]] const test_struct& get_value(const int*, float) const noexcept { return m_value; }

        private:
            [[rsl_reflect(rsl::test_attribute)]] test_struct m_value;
        };
    } // namespace test2

    [[rsl_reflect(rsl::test_attribute)]] constexpr float globalVal = 0.567f;
        
    [[rsl_reflect(rsl::test_attribute)]] constexpr float get_global_val() noexcept
    {
        return globalVal;
    }
} // namespace test
