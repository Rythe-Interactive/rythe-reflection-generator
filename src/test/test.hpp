#pragma once
#include <rsl/reflection>

namespace test
{
    struct [[rsl_reflect(rsl::dont_serialize, rsl::override_type_id("AC6BE37D-36B1-08D0-8F9F-D40A3E682C95"), rsl::versioned_type("test::test_struct", 4ull))]]
    test_struct_v4
    {
        [[rsl_reflect(rsl::test_attribute)]] int value;
        int get_value() { return value; }

    protected:
        int get_value_privately() { return value; }
        int mul_value(int val) { return value *= val; }
    };

    namespace test2
    {
        class [[rsl_reflect()]] test_class
        {
        public:
            test_class() = default;
            [[rsl_reflect(rsl::test_attribute)]] test_class(const test_struct_v4& value)
                : m_value(value)
            {}

            [[rsl_reflect(rsl::test_attribute)]] const test_struct_v4& get_value(const int*, float) const noexcept { return m_value; }

            struct [[rsl_reflect(rsl::test_attribute)]] nested_struct
            {
                int value;
            };

            const nested_struct& get_other_value() const noexcept { return m_otherValue; }

        private:
            [[rsl_reflect(rsl::test_attribute)]] test_struct_v4 m_value;
            [[rsl_reflect(rsl::test_attribute)]] nested_struct m_otherValue;
        };
    } // namespace test2

    [[rsl_reflect(rsl::test_attribute)]] constexpr float globalVal = 0.567f;
        
    [[rsl_reflect(rsl::test_attribute)]] constexpr float get_global_val() noexcept
    {
        return globalVal;
    }
} // namespace test
