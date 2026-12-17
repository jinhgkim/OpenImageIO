// Copyright Contributors to the OpenImageIO project.
// SPDX-License-Identifier: Apache-2.0
// https://github.com/AcademySoftwareFoundation/OpenImageIO

#pragma once

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <string>
#include <type_traits>

#ifndef _WIN32
#    include <sys/wait.h>
#endif

#include <OpenImageIO/simd.h>
#include <OpenImageIO/strutil.h>
#include <OpenImageIO/sysutil.h>


// Helper: print entire vectors. This makes the OIIO_CHECK_EQUAL macro
// work for std::vector.
template<typename T>
inline std::ostream&
operator<<(std::ostream& out, const std::vector<T>& v)
{
    out << '{' << OIIO::Strutil::join(v, ",") << '}';
    return out;
}


OIIO_NAMESPACE_BEGIN

namespace simd {
// Force a float-based abs and max to appear in namespace simd
inline float
abs(float x)
{
    return std::abs(x);
}
inline float
max(float x, float y)
{
    return std::max(x, y);
}
}  // namespace simd

namespace pvt {

class UnitTestFailureCounter {
public:
    UnitTestFailureCounter() noexcept : m_failures(0) {}
    ~UnitTestFailureCounter()
    {
        if (m_failures) {
            std::cout << Sysutil::Term(std::cout).ansi("red", "ERRORS!\n");
            std::exit(m_failures != 0);
        } else {
#ifndef OIIO_UNIT_TEST_QUIET_SUCCESS
            std::cout << Sysutil::Term(std::cout).ansi("green", "OK\n");
#endif
        }
    }
    const UnitTestFailureCounter& operator++() noexcept  // prefix
    {
        ++m_failures;
        return *this;
    }
    int operator++(int) noexcept { return m_failures++; }  // postfix
    UnitTestFailureCounter operator+=(int i) noexcept
    {
        m_failures += i;
        return *this;
    }
    operator int() const noexcept { return m_failures; }

private:
    int m_failures = 0;
};


template<typename X, typename Y>
inline bool
equal_approx(const X& x, const Y& y)
{
    using namespace simd;
    return all(abs((x) - (y)) <= 0.001f * max(abs(x), abs(y)));
}


// Helpers for the OIIO_CHECK_* comparison macros. Taking the values as
// function arguments evaluates each macro argument only once, and keeping the
// failure reports out of line keeps them from bloating the caller. Both
// matter for SIMD tests, where each argument may be a large expanded
// expression and the callers become very big functions that are slow to
// compile.

// Pass a D other than std::nullptr_t to also report "diff was <diff>".
template<typename X, typename Y, typename D = std::nullptr_t>
OIIO_NOINLINE void
report_compare_failure(const char* file, int line, const char* xstr,
                       const char* op, const char* ystr, const X& x, const Y& y,
                       const D& diff = nullptr)
{
    using ::operator<<;  // for the std::vector printer above
    std::cout << Sysutil::Term(std::cout).ansi("red,bold") << file << ":"
              << line << ":\n"
              << "FAILED: " << Sysutil::Term(std::cout).ansi("normal") << xstr
              << " " << op << " " << ystr << "\n"
              << "\tvalues were '" << x << "' and '" << y << "'";
    if constexpr (!std::is_same_v<D, std::nullptr_t>)
        std::cout << ", diff was " << diff;
    std::cout << "\n";
}

// The THRESH macros pass in `absf`, a lambda that calls std::abs, rather
// than calling std::abs here. A qualified call inside a template only sees
// the std::abs overloads declared before this header, but the macros used
// to expand std::abs at the call site, where callers may have declared
// std::abs overloads for their own types (such as Imath vectors). Calling it
// from a lambda written in the macro preserves that behavior.

// Cmp is a std comparison functor such as std::equal_to<>.
template<typename Cmp, typename X, typename Y>
inline bool
check_compare_impl(const X& x, const Y& y, const char* xstr, const char* op,
                   const char* ystr, const char* file, int line)
{
    if (Cmp()(x, y))
        return true;
    report_compare_failure(file, line, xstr, op, ystr, x, y);
    return false;
}

// Scalars are taken by value so that passing a static const data member that
// has no out-of-line definition does not odr-use it (link error).
template<typename Cmp, typename X, typename Y,
         OIIO_ENABLE_IF(std::is_scalar_v<X>&& std::is_scalar_v<Y>)>
inline bool
check_compare(X x, Y y, const char* xstr, const char* op, const char* ystr,
              const char* file, int line)
{
    return check_compare_impl<Cmp>(x, y, xstr, op, ystr, file, line);
}

template<typename Cmp, typename X, typename Y,
         OIIO_ENABLE_IF(!(std::is_scalar_v<std::decay_t<X>>
                          && std::is_scalar_v<std::decay_t<Y>>))>
inline bool
check_compare(const X& x, const Y& y, const char* xstr, const char* op,
              const char* ystr, const char* file, int line)
{
    return check_compare_impl<Cmp>(x, y, xstr, op, ystr, file, line);
}

template<typename X, typename Y, typename E, typename Abs>
inline bool
check_equal_thresh(const X& x, const Y& y, const E& eps, Abs absf,
                   const char* xstr, const char* ystr, const char* file,
                   int line)
{
    auto diff = absf(x - y);
    if (diff <= eps)
        return true;
    report_compare_failure(file, line, xstr, "==", ystr, x, y, diff);
    return false;
}

template<typename X, typename Y, typename EA, typename ER, typename Abs>
inline bool
check_equal_thresh_rel(const X& x, const Y& y, const EA& epsabs,
                       const ER& epsrel, Abs absf, const char* xstr,
                       const char* ystr, const char* file, int line)
{
    auto diff = absf(x - y);
    if (diff <= (epsabs + epsrel * std::max(absf(x), absf(y))))
        return true;
    report_compare_failure(file, line, xstr, "==", ystr, x, y, diff);
    return false;
}

template<typename X, typename Y>
inline bool
check_equal_approx(const X& x, const Y& y, const char* xstr, const char* ystr,
                   const char* file, int line)
{
    if (equal_approx(x, y))
        return true;
    report_compare_failure(file, line, xstr, "==", ystr, x, y, x - y);
    return false;
}

template<typename X, typename Y>
inline bool
check_simd_equal(const X& x, const Y& y, const char* xstr, const char* ystr,
                 const char* file, int line)
{
    using namespace simd;
    if (all(x == y))
        return true;
    report_compare_failure(file, line, xstr, "==", ystr, x, y);
    return false;
}

template<typename X, typename Y>
OIIO_NOINLINE void
report_simd_thresh_failure(const char* file, int line, const char* xstr,
                           const char* ystr, const X& x, const Y& y)
{
    using namespace simd;
    Strutil::print("{}{}:{}:\nFAILED: {}{} == {}\n",
                   Sysutil::Term(std::cout).ansi("red,bold"), file, line,
                   Sysutil::Term(std::cout).ansi("normal"), xstr, ystr);
    Strutil::print("\tvalues were '{:.8g}' and '{:.8g}', diff was {:.8g}\n", x,
                   y, abs(x - y));
}

template<typename X, typename Y, typename E>
inline bool
check_simd_equal_thresh(const X& x, const Y& y, const E& eps, const char* xstr,
                        const char* ystr, const char* file, int line)
{
    using namespace simd;
    if (all(abs(x - y) <= eps))
        return true;
    report_simd_thresh_failure(file, line, xstr, ystr, x, y);
    return false;
}


}  // end namespace pvt

OIIO_NAMESPACE_END

static OIIO::pvt::UnitTestFailureCounter unit_test_failures;



/// OIIO_CHECK_* macros checks if the conditions is met, and if not,
/// prints an error message indicating the module and line where the
/// error occurred, but does NOT abort.  This is helpful for unit tests
/// where we do not want one failure.
#define OIIO_CHECK_ASSERT(x)                                                  \
    ((x) ? ((void)0)                                                          \
         : ((std::cout << OIIO::Sysutil::Term(std::cout).ansi("red,bold")     \
                       << __FILE__ << ":" << __LINE__ << ":\n"                \
                       << "FAILED: "                                          \
                       << OIIO::Sysutil::Term(std::cout).ansi("normal") << #x \
                       << "\n"),                                              \
            (void)++unit_test_failures))

#define OIIO_CHECK_EQUAL(x, y)                                         \
    (OIIO::pvt::check_compare<std::equal_to<>>((x), (y), #x, "==", #y, \
                                               __FILE__, __LINE__)     \
         ? ((void)0)                                                   \
         : (void)++unit_test_failures)

#define OIIO_CHECK_FALSE(x) OIIO_CHECK_EQUAL(x, false)

// std::abs as a lambda, so the THRESH macros look it up at the call site.
#define OIIO_UNITTEST_ABS_ [](const auto& v_) { return std::abs(v_); }

#define OIIO_CHECK_EQUAL_THRESH(x, y, eps)                                  \
    (OIIO::pvt::check_equal_thresh((x), (y), (eps), OIIO_UNITTEST_ABS_, #x, \
                                   #y, __FILE__, __LINE__)                  \
         ? ((void)0)                                                        \
         : (void)++unit_test_failures)

#define OIIO_CHECK_EQUAL_THRESH_REL(x, y, epsabs, epsrel)                    \
    (OIIO::pvt::check_equal_thresh_rel((x), (y), (epsabs), (epsrel),         \
                                       OIIO_UNITTEST_ABS_, #x, #y, __FILE__, \
                                       __LINE__)                             \
         ? ((void)0)                                                         \
         : (void)++unit_test_failures)

#define OIIO_CHECK_EQUAL_APPROX(x, y)                                    \
    (OIIO::pvt::check_equal_approx((x), (y), #x, #y, __FILE__, __LINE__) \
         ? ((void)0)                                                     \
         : (void)++unit_test_failures)

#define OIIO_CHECK_NE(x, y)                                                \
    (OIIO::pvt::check_compare<std::not_equal_to<>>((x), (y), #x, "!=", #y, \
                                                   __FILE__, __LINE__)     \
         ? ((void)0)                                                       \
         : (void)++unit_test_failures)

#define OIIO_CHECK_LT(x, y)                                                 \
    (OIIO::pvt::check_compare<std::less<>>((x), (y), #x, "<", #y, __FILE__, \
                                           __LINE__)                        \
         ? ((void)0)                                                        \
         : (void)++unit_test_failures)

#define OIIO_CHECK_GT(x, y)                                                    \
    (OIIO::pvt::check_compare<std::greater<>>((x), (y), #x, ">", #y, __FILE__, \
                                              __LINE__)                        \
         ? ((void)0)                                                           \
         : (void)++unit_test_failures)

#define OIIO_CHECK_LE(x, y)                                              \
    (OIIO::pvt::check_compare<std::less_equal<>>((x), (y), #x, "<=", #y, \
                                                 __FILE__, __LINE__)     \
         ? ((void)0)                                                     \
         : (void)++unit_test_failures)

#define OIIO_CHECK_GE(x, y)                                                 \
    (OIIO::pvt::check_compare<std::greater_equal<>>((x), (y), #x, ">=", #y, \
                                                    __FILE__, __LINE__)     \
         ? ((void)0)                                                        \
         : (void)++unit_test_failures)


// Special SIMD related equality checks that use all()
#define OIIO_CHECK_SIMD_EQUAL(x, y)                                    \
    (OIIO::pvt::check_simd_equal((x), (y), #x, #y, __FILE__, __LINE__) \
         ? ((void)0)                                                   \
         : (void)++unit_test_failures)

#define OIIO_CHECK_SIMD_EQUAL_THRESH(x, y, eps)                            \
    (OIIO::pvt::check_simd_equal_thresh((x), (y), (eps), #x, #y, __FILE__, \
                                        __LINE__)                          \
         ? ((void)0)                                                       \
         : (void)++unit_test_failures)


// Test if ImageBuf operation got an error. It's a lot like simply testing
// OIIO_CHECK_ASSERT(x), but if x is false, it will get an error message
// from the buffer and incorporate it into the failure message.
// Call like this, for example:
//    ImageBuf buf;
//    OIIO_CHECK_IMAGEBUF_STATUS(buf,
//        ImageBufAlgo::Func (buf, ...)
//    );
#define OIIO_CHECK_IMAGEBUF_STATUS(buf, x)                                    \
    ((x && !buf.has_error())                                                  \
         ? ((void)0)                                                          \
         : ((std::cout << OIIO::Sysutil::Term(std::cout).ansi("red,bold")     \
                       << __FILE__ << ":" << __LINE__ << ":\n"                \
                       << "FAILED: "                                          \
                       << OIIO::Sysutil::Term(std::cout).ansi("normal") << #x \
                       << ": " << buf.geterror() << "\n"),                    \
            (void)++unit_test_failures))



// Death tests check that a piece of code aborts, as a failed contract
// assertion does, without ending the test program. The program runs itself
// again as a child process that runs only the named case, and the parent
// checks how the child ended and what it printed. Usage:
//
//     static void index_past_end() { ... code that should abort ... }
//
//     int main(int argc, char* argv[])
//     {
//         // In the child, runs the requested case and exits.
//         OIIO_DEATH_TEST_CASES(argc, argv, { "index_past_end", index_past_end });
//         ...
//         OIIO_CHECK_DEATH("index_past_end", "Contract assertion failed");
//     }

OIIO_NAMESPACE_BEGIN
namespace pvt {

// The child reports what happened through its exit code, which survives
// the shell that popen runs on every platform. A SIGABRT handler turns an
// abort into DeathTestAborted, because the way an abort shows up to the
// parent otherwise differs by platform and shell.
enum DeathTestExit : int {
    DeathTestAborted     = 86,
    DeathTestDidNotDie   = 87,
    DeathTestUnknownCase = 88,
};

struct DeathTestCase {
    const char* name;
    void (*func)();
};

struct DeathTestResult {
    bool spawned  = false;
    int exit_code = -1;
    std::string output;  // the child's stdout and stderr
};

inline constexpr const char* death_test_flag = "--oiio-death-test=";



// If the command line asks for one of `cases`, run it and exit the process.
// Otherwise, return and let the program run normally.
inline void
death_test_child(int argc, char* argv[],
                 std::initializer_list<DeathTestCase> cases)
{
    if (argc < 2)
        return;
    string_view arg(argv[1]);
    if (!Strutil::parse_prefix(arg, death_test_flag))
        return;
    for (const auto& c : cases) {
        if (arg != c.name)
            continue;
#ifdef _MSC_VER
        // No abort message box or Windows Error Reporting in the child.
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
        std::signal(SIGABRT, [](int) { std::_Exit(DeathTestAborted); });
        c.func();
        std::fflush(stdout);
        std::fflush(stderr);
        std::_Exit(DeathTestDidNotDie);
    }
    std::_Exit(DeathTestUnknownCase);
}



// Run case `name` in a child copy of this program and collect the result.
inline DeathTestResult
run_death_test(string_view name)
{
    DeathTestResult result;
    std::string cmd = Strutil::format("\"{}\" {}{} 2>&1",
                                      Sysutil::this_program_path(),
                                      death_test_flag, name);
    std::fflush(stdout);
    std::fflush(stderr);
#ifdef _WIN32
    // _popen runs `cmd.exe /c <cmd>`, which strips one pair of outer quotes
    // when the command has more than two, so add a pair to keep the quotes
    // around the program path.
    cmd       = "\"" + cmd + "\"";
    FILE* out = _wpopen(Strutil::utf8_to_utf16wstring(cmd).c_str(), L"r");
#else
    FILE* out = popen(cmd.c_str(), "r");
#endif
    if (!out)
        return result;
    result.spawned = true;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), out)) > 0)
        result.output.append(buf, n);
#ifdef _WIN32
    result.exit_code = _pclose(out);
#else
    int status       = pclose(out);
    result.exit_code = (status != -1 && WIFEXITED(status)) ? WEXITSTATUS(status)
                                                           : -1;
#endif
    return result;
}



inline bool
death_test_passed(const DeathTestResult& result, string_view pattern)
{
    return result.spawned && result.exit_code == DeathTestAborted
           && Strutil::contains(result.output, pattern);
}



inline const char*
death_test_why(const DeathTestResult& result)
{
    if (!result.spawned)
        return "could not start the child process";
    switch (result.exit_code) {
    case DeathTestDidNotDie: return "did not abort";
    case DeathTestUnknownCase: return "no such case in OIIO_DEATH_TEST_CASES";
    case DeathTestAborted: return "aborted, but the output did not match";
    default: return "ended some other way";
    }
}



OIIO_NOINLINE inline bool
check_death(string_view name, string_view pattern, const char* file, int line)
{
    DeathTestResult result = run_death_test(name);
    if (death_test_passed(result, pattern))
        return true;
    const char* why = death_test_why(result);
    std::cout << Sysutil::Term(std::cout).ansi("red,bold") << file << ":"
              << line << ":\n"
              << "FAILED: " << Sysutil::Term(std::cout).ansi("normal")
              << "death test \"" << name << "\" " << why << " (exit code "
              << result.exit_code << ", expected output containing \""
              << pattern << "\")\n"
              << "\tchild output was:\n"
              << result.output << "\n";
    return false;
}

}  // namespace pvt
OIIO_NAMESPACE_END


/// OIIO_DEATH_TEST_CASES(argc, argv, {"name", func}, ...) lists the death
/// test cases of a test program. Call it first thing in main().
#define OIIO_DEATH_TEST_CASES(argc, argv, ...) \
    OIIO::pvt::death_test_child(argc, argv, { __VA_ARGS__ })

/// OIIO_CHECK_DEATH(name, pattern) passes if the named case aborts and its
/// output contains `pattern`.
#define OIIO_CHECK_DEATH(name, pattern)                            \
    (OIIO::pvt::check_death((name), (pattern), __FILE__, __LINE__) \
         ? ((void)0)                                               \
         : (void)++unit_test_failures)
