#include "lix/libutil/serialise.hh"
#include "lix/libutil/error.hh"
#include "lix/libutil/fmt.hh"
#include "lix/libexpr/pos-table.hh"
#include "lix/libutil/generator.hh"
#include "lix/libutil/ref.hh"
#include "lix/libutil/types.hh"

#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <limits.h>
#include <gtest/gtest.h>

#include <numeric>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace nix {

// don't deduce the type of `val` for added insurance.
template<typename T>
static std::string toWire(const std::type_identity_t<T> & val)
{
    std::string result;
    auto g = [](const auto & val) -> WireFormatGenerator { co_yield val; }(val);
    while (auto buffer = g.next()) {
        result.append(buffer->data(), buffer->size());
    }
    return result;
}

inline void addFrame(std::string & wire, std::string_view payload)
{
    wire += toWire<uint64_t>(payload.size());
    wire += payload;
}

TEST(WireFormatGenerator, uint64_t)
{
    auto s = toWire<uint64_t>(42);
    ASSERT_EQ(s, std::string({42, 0, 0, 0, 0, 0, 0, 0}));
}

TEST(WireFormatGenerator, string_view)
{
    auto s = toWire<std::string_view>("");
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            0, 0, 0, 0, 0, 0, 0, 0,
            // data (omitted)
        })
    );
    // clang-format on

    s = toWire<std::string_view>("test");
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            4, 0, 0, 0, 0, 0, 0, 0,
            // data
            't', 'e', 's', 't',
            // padding
            0, 0, 0, 0,
        })
    );
    // clang-format on

    s = toWire<std::string_view>("longer string");
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            13, 0, 0, 0, 0, 0, 0, 0,
            // data
            'l', 'o', 'n', 'g', 'e', 'r', ' ', 's', 't', 'r', 'i', 'n', 'g',
            // padding
            0, 0, 0,
        })
    );
    // clang-format on
}

TEST(WireFormatGenerator, StringSet)
{
    auto s = toWire<StringSet>({});
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            0, 0, 0, 0, 0, 0, 0, 0,
            // data (omitted)
        })
    );
    // clang-format on

    s = toWire<StringSet>({"a", ""});
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            2, 0, 0, 0, 0, 0, 0, 0,
            // data ""
            0, 0, 0, 0, 0, 0, 0, 0,
            // data "a"
            1, 0, 0, 0, 0, 0, 0, 0, 'a', 0, 0, 0, 0, 0, 0, 0,
        })
    );
    // clang-format on
}

TEST(WireFormatGenerator, Strings)
{
    auto s = toWire<Strings>({});
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            0, 0, 0, 0, 0, 0, 0, 0,
            // data (omitted)
        })
    );
    // clang-format on

    s = toWire<Strings>({"a", ""});
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            // length
            2, 0, 0, 0, 0, 0, 0, 0,
            // data "a"
            1, 0, 0, 0, 0, 0, 0, 0, 'a', 0, 0, 0, 0, 0, 0, 0,
            // data ""
            0, 0, 0, 0, 0, 0, 0, 0,
        })
    );
    // clang-format on
}

TEST(WireFormatGenerator, Error)
{
    PosTable pt;
    auto o = pt.addOrigin(Pos::String{make_ref<std::string>("test")}, 4);

    auto s = toWire<Error>(Error{ErrorInfo{
        .level = lvlInfo,
        .msg = HintFmt("foo"),
        .pos = pt[o.add(1)],
        .traces = {{.pos = pt[o.add(2)], .hint = HintFmt("b %1%", "foo")}},
    }});
    // NOTE position of the error and all traces are ignored
    // by the wire format
    // clang-format off
    ASSERT_EQ(
        s,
        std::string({
            5, 0, 0, 0, 0, 0, 0, 0, 'E', 'r', 'r', 'o', 'r', 0, 0, 0,
            3, 0, 0, 0, 0, 0, 0, 0,
            5, 0, 0, 0, 0, 0, 0, 0, 'E', 'r', 'r', 'o', 'r', 0, 0, 0,
            3, 0, 0, 0, 0, 0, 0, 0, 'f', 'o', 'o', 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            1, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            16, 0, 0, 0, 0, 0, 0, 0,
            'b', ' ', '\x1b', '[', '3', '5', ';', '1', 'm', 'f', 'o', 'o', '\x1b', '[', '0', 'm',
        })
    );
    // clang-format on
}

TEST(WireFormatGenerator, exampleMessage)
{
    auto gen = []() -> WireFormatGenerator {
        std::set<std::string> foo{"a", "longer string", ""};
        co_yield 42;
        co_yield foo;
        co_yield std::string_view("test");
        co_yield true;
    }();

    std::vector<char> full;
    while (auto s = gen.next()) {
        full.insert(full.end(), s->begin(), s->end());
    }

    ASSERT_EQ(
        full,
        (std::vector<char>{
            // clang-format off
            // 42
            42, 0, 0, 0, 0, 0, 0, 0,
            // foo
            3, 0, 0, 0, 0, 0, 0, 0,
            /// ""
            0, 0, 0, 0, 0, 0, 0, 0,
            /// a
            1, 0, 0, 0, 0, 0, 0, 0,
            'a', 0, 0, 0, 0, 0, 0, 0,
            /// longer string
            13, 0, 0, 0, 0, 0, 0, 0,
            'l', 'o', 'n', 'g', 'e', 'r', ' ', 's', 't', 'r', 'i', 'n', 'g', 0, 0, 0,
            // foo done
            // test
            4, 0, 0, 0, 0, 0, 0, 0,
            't', 'e', 's', 't', 0, 0, 0, 0,
            // true
            1, 0, 0, 0, 0, 0, 0, 0,
            //clang-format on
            }));
}

TEST(GeneratorSource, works)
{
    GeneratorSource src = []() -> Generator<Bytes> {
        co_yield std::span{"", 0};
        co_yield std::span{"a", 1};
        co_yield std::span{"", 0};
        co_yield std::span{"bcd", 3};
        co_yield std::span{"", 0};
    }();

    char buf[2];
    ASSERT_EQ(src.read(buf, sizeof(buf)), 1);
    ASSERT_EQ(buf[0], 'a');
    ASSERT_EQ(src.read(buf, sizeof(buf)), 2);
    ASSERT_EQ(buf[0], 'b');
    ASSERT_EQ(buf[1], 'c');
    ASSERT_EQ(src.read(buf, sizeof(buf)), 1);
    ASSERT_EQ(buf[0], 'd');
    ASSERT_THROW(src.read(buf, sizeof(buf)), EndOfFile);
}

struct CountingSource : Source
{
    std::string data;
    size_t pos = 0;
    size_t maxRead;
    size_t largestRead = 0;
    size_t readCalls = 0;

    CountingSource(std::string data, size_t maxRead) : data(std::move(data)), maxRead(maxRead) {}

    size_t read(char * buf, size_t len) override
    {
        if (pos >= data.size()) {
            throw EndOfFile("end of CountingSource");
        }
        largestRead = std::max(largestRead, len);
        readCalls += 1;
        auto n = std::min({len, maxRead, data.size() - pos});
        memcpy(buf, data.data() + pos, n);
        pos += n;
        return n;
    }
};

TEST(FramedSource, readsFramesInOrder)
{
    std::string wire;
    addFrame(wire, "hello");
    addFrame(wire, " ");
    addFrame(wire, "world");

    StringSource from(wire);
    FramedSource src(from);

    ASSERT_EQ(src.drain(), "hello world");
}

TEST(FramedSource, pushesEndOfFileAfterTheTerminator)
{
    std::string wire;
    addFrame(wire, "abc");
    wire += toWire<uint64_t>(0);

    StringSource from(wire);
    FramedSource src(from);

    char buf[3];
    ASSERT_EQ(src.read(buf, sizeof(buf)), 3);
    ASSERT_EQ(std::string_view(buf, 3), "abc");
    ASSERT_EQ(src.read(buf, sizeof(buf)), 0);
    ASSERT_THROW(src.read(buf, sizeof(buf)), EndOfFile);
}

TEST(FramedSource, aShortReadStaysInsideTheFrame)
{
    std::string wire;
    addFrame(wire, "abcd");
    addFrame(wire, "ef");

    // the underlying source will hand out one byte at a time
    CountingSource from(wire, 1);
    FramedSource src(from);

    char buf[3];
    src(buf, sizeof(buf));
    ASSERT_EQ(std::string_view(buf, 3), "abc");
    ASSERT_EQ(src.read(buf, sizeof(buf)), 1);
    ASSERT_EQ(std::string_view(buf, 1), "d");
    src(buf, 2);
    ASSERT_EQ(std::string_view(buf, 2), "ef");
}

TEST(FramedSource, buffersSmallReadsWithinAFrame)
{
    std::string payload(4, 'x');
    std::string wire;
    addFrame(wire, payload);

    CountingSource from(wire, 1024);
    FramedSource src(from);

    char buf[1];
    for (size_t i = 0; i < payload.size(); ++i) {
        ASSERT_EQ(src.read(buf, sizeof(buf)), 1);
        ASSERT_EQ(buf[0], 'x');
    }

    ASSERT_EQ(from.readCalls, 2);
}

TEST(FramedSource, aHugeDeclaredFrameDoesNotPreallocateOrReadAtOnce)
{
    std::string wire = toWire<uint64_t>(std::numeric_limits<uint32_t>::max());
    wire += "xy";

    CountingSource from(wire, 1);
    {
        FramedSource src(from);
        char buf[1];
        ASSERT_EQ(src.read(buf, sizeof(buf)), 1);
        ASSERT_EQ(buf[0], 'x');

        from.largestRead = 0;
    }

    // this is the draining procedure and the reads can never exceed 64 KiB steps.
    ASSERT_EQ(from.pos, wire.size());
    ASSERT_LE(from.largestRead, 64 * 1024);
}

TEST(FramedSource, theDestructorDrainsPendingFramesInBoundedSteps)
{
    std::string wire;
    addFrame(wire, "first");
    addFrame(wire, std::string(300L * 1024, 'x'));
    addFrame(wire, "last");

    CountingSource from(wire, 1024);
    {
        FramedSource src(from);
        char buf[5];
        ASSERT_EQ(src.read(buf, sizeof(buf)), 5);
        ASSERT_EQ(std::string_view(buf, 5), "first");
        from.largestRead = 0;
    }

    ASSERT_THROW(from.read(nullptr, 0), EndOfFile);
    ASSERT_EQ(from.pos, wire.size());
    ASSERT_LE(from.largestRead, 64 * 1024);
}

TEST(FramedSource, theDestructorStopsAtTheEndOfTheFrameStream)
{
    std::string wire;
    addFrame(wire, "payload");
    // a plain terminator then unrelated bytes belonging to the caller
    wire += toWire<uint64_t>(0);
    wire += "trailing";

    CountingSource from(wire, 1024);
    size_t posBeforeDestructor = 0;
    size_t posAfterHeader = 0;
    {
        FramedSource src(from);
        char buf[8];
        ASSERT_EQ(src.read(buf, sizeof(buf)), 7);
        posBeforeDestructor = from.pos;
        posAfterHeader = posBeforeDestructor + sizeof(uint64_t);
    }

    // the draining procedure is not allowed to consumer caller's bytes.
    ASSERT_EQ(from.pos, posAfterHeader);
    ASSERT_EQ(from.data.substr(from.pos), "trailing");
}

}
