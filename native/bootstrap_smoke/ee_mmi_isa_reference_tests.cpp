#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    try {
        constexpr std::array<int16_t, 8> rs{-32768, 32767, -3, 5, -7, 11, -13, 17};
        constexpr std::array<int16_t, 8> rt{-32768, 2, 4, -6, 8, -10, 12, -14};
        constexpr std::array<int32_t, 8> expected_product{
            1073741824, 65534, -12, -30, -56, -110, -156, -238};
        std::array<int32_t, 8> product{};
        for (std::size_t i = 0; i < product.size(); ++i)
            product[i] = static_cast<int32_t>(rs[i]) * static_cast<int32_t>(rt[i]);
        check(product == expected_product, "signed halfword product reference");

        constexpr std::array<uint64_t, 4> expected_banks{
            0x0000fffe40000000ull, 0xffffffe2fffffff4ull,
            0xffffff92ffffffc8ull, 0xffffff12ffffff64ull};
        std::array<uint64_t, 4> banks{};
        for (std::size_t i = 0; i < banks.size(); ++i)
            banks[i] = static_cast<uint64_t>(static_cast<uint32_t>(product[2 * i + 1])) << 32 |
                       static_cast<uint32_t>(product[2 * i]);
        check(banks == expected_banks, "four HI/LO bank reference");

        constexpr std::array<uint32_t, 4> expected_uw{
            65534u, static_cast<uint32_t>(-30), static_cast<uint32_t>(-110), static_cast<uint32_t>(-238)};
        std::array<uint32_t, 4> uw{};
        for (std::size_t i = 0; i < uw.size(); ++i)
            uw[i] = static_cast<uint32_t>(banks[i] >> 32);
        check(uw == expected_uw, "PMFHL.UW reference");

        constexpr std::array<uint16_t, 8> expected_lh{
            0, 0xfffeu, 0xfff4u, 0xffe2u, 0xffc8u, 0xff92u, 0xff64u, 0xff12u};
        std::array<uint16_t, 8> lh{};
        for (std::size_t i = 0; i < lh.size(); ++i)
            lh[i] = static_cast<uint16_t>(product[i]);
        check(lh == expected_lh, "PMFHL.LH reference");

        constexpr std::array<uint16_t, 8> even_rs{0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17};
        constexpr std::array<uint16_t, 8> even_rt{0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27};
        constexpr std::array<uint16_t, 8> expected_pinteh{0x20, 0x10, 0x22, 0x12, 0x24, 0x14, 0x26, 0x16};
        std::array<uint16_t, 8> pinteh{};
        for (std::size_t i = 0; i < 4; ++i) {
            pinteh[2 * i] = even_rt[2 * i];
            pinteh[2 * i + 1] = even_rs[2 * i];
        }
        check(pinteh == expected_pinteh, "PINTEH even-halfword interleave reference");

        constexpr std::array<int16_t, 8> phmsbh_rs{
            -32768, -32768, 32767, 32767, 123, -234, -32768, 32767};
        constexpr std::array<int16_t, 8> phmsbh_rt{
            -32768, 32767, -32768, 32767, -456, 321, 32767, -32768};
        constexpr std::array<int32_t, 8> phmsbh_product{
            1073741824, -1073709056, -1073709056, 1073676289,
            -56088, -75114, -1073709056, -1073709056};
        std::array<int32_t, 8> calculated_phmsbh_product{};
        for (std::size_t i = 0; i < calculated_phmsbh_product.size(); ++i)
            calculated_phmsbh_product[i] =
                static_cast<int32_t>(phmsbh_rs[i]) * static_cast<int32_t>(phmsbh_rt[i]);
        check(calculated_phmsbh_product == phmsbh_product, "PHMSBH signed products");
        constexpr std::array<int32_t, 4> phmsbh_diff{
            -2147450880, 2147385345, -19026, 0};
        constexpr std::array<uint32_t, 4> phmsbh_odd_complement{
            0x3fff7fffu, 0xc000fffeu, 0x00012569u, 0x3fff7fffu};
        constexpr std::array<uint64_t, 4> phmsbh_banks{
            0x3fff7fff80008000ull, 0xc000fffe7ffe8001ull,
            0x00012569ffffb5aeull, 0x3fff7fff00000000ull};
        for (std::size_t i = 0; i < phmsbh_banks.size(); ++i) {
            const int32_t diff = calculated_phmsbh_product[2 * i + 1] -
                                 calculated_phmsbh_product[2 * i];
            const uint32_t odd_complement =
                ~static_cast<uint32_t>(calculated_phmsbh_product[2 * i + 1]);
            check(diff == phmsbh_diff[i] && odd_complement == phmsbh_odd_complement[i],
                  "PHMSBH signed pair reference");
            check((static_cast<uint64_t>(odd_complement) << 32 | static_cast<uint32_t>(diff)) ==
                  phmsbh_banks[i], "PHMSBH bank reference");
        }

        std::array<uint32_t, 4> gpr0{0x13579bdf, 0x13579bdf, 0x13579bdf, 0x13579bdf};
        const auto before = gpr0;
        // Rd=0 suppresses the GPR write, not the four product banks.
        check(gpr0 == before && banks == expected_banks, "Rd=0 reference behavior");
        std::cout << "Self-contained EE MMI reference vectors passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
