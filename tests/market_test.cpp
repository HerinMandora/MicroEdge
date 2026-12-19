#include "microedge/market.hpp"
#include <fstream>
#include <gtest/gtest.h>
#include <zlib.h>
using namespace edge;
namespace {
unsigned crc(std::string_view s) {
    return crc32(0, reinterpret_cast<const Bytef *>(s.data()), s.size());
}
Level l(const char *p, const char *q) {
    return {Decimal::parse(p), Decimal::parse(q)};
}
Change simple() {
    return {"BTC/USD", "", true, crc("10211003"), {l("100", "3")}, {l("102", "1")}};
}
} // namespace
TEST(Book, PublishedSnapshot) {
    std::ifstream in(FIXTURE);
    std::string line;
    ASSERT_TRUE(std::getline(in, line));
    auto c = decode(line).books;
    ASSERT_EQ(c.size(), 1u);
    Book b;
    b.apply(c.front());
    EXPECT_EQ(b.checksum(), 3310070434u);
    EXPECT_EQ(b.asks().size(), 10u);
    EXPECT_EQ(b.bids()[0].price.value(), 45283.5);
}
TEST(Book, OrderedEditsAndInvalidation) {
    Book b;
    b.apply(simple());
    auto c = simple();
    c.snapshot = false;
    c.asks.clear();
    c.bids = {l("99", "2"), l("100", "4"), l("100", "0")};
    c.crc = crc("1021992");
    b.apply(c);
    EXPECT_EQ(b.bids().size(), 1u);
    EXPECT_EQ(b.bids()[0].price.value(), 99);
    c.crc++;
    EXPECT_THROW(b.apply(c), ChecksumError);
    EXPECT_FALSE(b.ready());
    EXPECT_THROW(b.apply(c), std::runtime_error);
    b.apply(simple());
    EXPECT_TRUE(b.ready());
}
TEST(Book, TruncateAfterEntireBatch) {
    Book b;
    auto c = simple();
    for (int k = 99; k >= 89; --k)
        c.bids.push_back({Decimal::parse(std::to_string(k)), Decimal::parse("1")});
    c.bids.push_back(l("100", "0"));
    std::string s = "1021";
    for (int k = 99; k >= 90; --k)
        s += std::to_string(k) + "1";
    c.crc = crc(s);
    b.apply(c);
    EXPECT_EQ(b.bids().back().price.value(), 90);
}
TEST(Decimal, TokensScaleExponentAndBounds) {
    EXPECT_EQ(Decimal::parse("1.00e-6").digits(), "100");
    EXPECT_EQ(Decimal::parse("100.0").units, Decimal::parse("1e2").units);
    EXPECT_THROW(Decimal::parse("99999999999999999999"), std::exception);
    EXPECT_THROW(Decimal::parse("0.000000001"), std::exception);
    EXPECT_THROW(Decimal::parse("-1"), std::exception);
}
TEST(Indicators, PricesVolumesAndVolatility) {
    Book b;
    Window w;
    EXPECT_THROW(measure(b, w), std::domain_error);
    b.apply(simple());
    auto f = measure(b, w);
    EXPECT_EQ(f.mid, 101);
    EXPECT_EQ(f.micro, 101.5);
    EXPECT_EQ(f.spread, 2);
    EXPECT_NEAR(f.bps, 2. / 101 * 10000, 1e-12);
    EXPECT_EQ(f.obi[0], .5);
    EXPECT_FALSE(f.volatility);
    EXPECT_FALSE(measure(b, w).volatility);
    EXPECT_EQ(*measure(b, w).volatility, 0);
}
TEST(Book, RejectMalformedOrCrossed) {
    EXPECT_THROW(decode("{"), std::exception);
    EXPECT_THROW(decode(R"({"success":false})"), std::exception);
    EXPECT_TRUE(decode(R"({"channel":"heartbeat"})").books.empty());
    auto c = simple();
    c.bids = {l("103", "3")};
    Book b;
    EXPECT_THROW(b.apply(c), std::runtime_error);
    EXPECT_FALSE(b.ready());
}
