#pragma once
///@file

#include "lix/libutil/types.hh"
#include "lix/libutil/error.hh"
#include "lix/libutil/config.hh"
#include "lix/libutil/log-format.hh" // IWYU pragma: keep
#include "result.hh"
#include "serialise.hh"
#include <kj/async.h>
#include <optional>

namespace nix {

enum ActivityType : uint8_t {
    actUnknown = 0,

    /** Fields:
     * 0: string: store path being copied
     * 1: string: URI of source store
     * 2: string: URI of destination store
     */
    actCopyPath = 100,

    /** Fields:
     * 0: string: URI of the file being transfered
     */
    actFileTransfer = 101,

    actRealise = 102,
    actCopyPaths = 103,
    actBuilds = 104,

    /** Fields:
     * 0: string: path to store derivation being built.
     * 1: string: representing the machine this is being built on. Empty string if local machine.
     * 2: int: curRound, not used anymore, always 1?
     * 3: int: nrRounds, not used anymore always 1?
     */
    actBuild = 105,

    actOptimiseStore = 106,
    actVerifyPaths = 107,

    /** Fields:
     * 0: string: store path
     * 1: string: substituter
     */
    actSubstitute = 108,

    /** Fields:
     * 0: string: store path
     * 1: string: substituter
     */
    actQueryPathInfo = 109,

    /** Fields:
     * 0: string: store path
     */
    actPostBuildHook = 110,

    actBuildWaiting = 111,
};

template<>
struct json::is_integral_enum<ActivityType> : std::true_type {};

enum ResultType : uint8_t {
    /** Fields:
     * 0: int: bytes linked
     */
    resFileLinked = 100,

    /** Fields:
     * 0: string: last line
     */
    resBuildLogLine = 101,
    resUntrustedPath = 102,
    resCorruptedPath = 103,

    /** Fields:
     * 0: string: phase name
     */
    resSetPhase = 104,

    /** Fields:
     * 0: int: done
     * 1: int: expected
     * 2: int: running
     * 3: int: failed
     */
    resProgress = 105,

    /** Fields:
     * 0: int: ActivityType
     * 1: int: expected
     */
    resSetExpected = 106,

    /** Fields:
     * 0: string: last line
     */
    resPostBuildLogLine = 107,
};

template<>
struct json::is_integral_enum<ResultType> : std::true_type {};

typedef uint64_t ActivityId;

struct LoggerSettings : Config
{
#include "lix/libutil/logging-settings.gen.inc"
};

extern LoggerSettings loggerSettings;

class Activity;
class WrappedLogger;

class Logger
{
    friend class Activity;
    friend WrappedLogger;

public:

    enum class [[nodiscard]] BufferState {
        HasSpace,
        NeedsFlush,
    };

    struct Field
    {
        // FIXME: use std::variant.
        enum { tInt = 0, tString = 1 } type;
        uint64_t i = 0;
        std::string s;
        Field(const std::string & s) : type(tString), s(s) { }
        Field(const char * s) : type(tString), s(s) { }
        Field(const uint64_t & i) : type(tInt), i(i) { }
    };

    typedef std::vector<Field> Fields;

    virtual ~Logger() { }

    virtual void pause() { };
    virtual void resetProgress() { };
    virtual void resume() { };

    // Whether the logger prints the whole build log
    virtual bool isVerbose() { return false; }

    virtual BufferState bufferState() const
    {
        return BufferState::HasSpace;
    }

    virtual BufferState log(Verbosity lvl, std::string_view s) = 0;

    virtual BufferState logEI(const ErrorInfo & ei) = 0;

    BufferState logEI(Verbosity lvl, ErrorInfo ei)
    {
        ei.level = lvl;
        return logEI(ei);
    }

    Activity startActivity(
        Verbosity lvl,
        ActivityType type,
        const std::string & s,
        const Fields & fields = {},
        const Activity * parent = nullptr
    );

    Activity
    startActivity(ActivityType type, const Fields & fields = {}, const Activity * parent = nullptr);

    virtual kj::Promise<Result<void>> flush()
    {
        return {result::success()};
    }

protected:
    virtual BufferState startActivityImpl(
        ActivityId act,
        Verbosity lvl,
        ActivityType type,
        const std::string & s,
        const Fields & fields,
        ActivityId parent
    )
    {
        return BufferState::HasSpace;
    }

    virtual BufferState stopActivityImpl(ActivityId act)
    {
        return BufferState::HasSpace;
    }

    virtual BufferState resultImpl(ActivityId act, ResultType type, const Fields & fields)
    {
        return BufferState::HasSpace;
    }

public:
    virtual void writeToStdout(std::string_view s);

    template<typename... Args>
    inline void cout(const Args & ... args)
    {
        writeToStdout(fmt(args...));
    }

    /**
     * Try to interactively ask the given question to the user.
     * If not interactive, or if the answer is an empty string, return std::optional{}
     */
    virtual std::optional<std::string> ask(std::string_view s)
    { return {}; }

    virtual void setPrintBuildLogs(bool printBuildLogs)
    { }

    virtual void setPrintMultiline(bool printMultiline)
    { }
};

class WrappedLogger : public Logger
{
protected:
    Logger * parent;

    explicit WrappedLogger(Logger & parent) : parent(&parent) {}

public:
    void pause() override
    {
        parent->pause();
    }
    void resetProgress() override
    {
        parent->resetProgress();
    }
    void resume() override
    {
        parent->resume();
    }
    bool isVerbose() override
    {
        return parent->isVerbose();
    }
    BufferState bufferState() const override
    {
        return parent->bufferState();
    }
    kj::Promise<Result<void>> flush() override
    {
        return parent->flush();
    }
    void writeToStdout(std::string_view s) override
    {
        parent->writeToStdout(s);
    }
    std::optional<std::string> ask(std::string_view s) override
    {
        return parent->ask(s);
    }
    void setPrintBuildLogs(bool printBuildLogs) override
    {
        parent->setPrintBuildLogs(printBuildLogs);
    }
    void setPrintMultiline(bool printMultiline) override
    {
        parent->setPrintMultiline(printMultiline);
    }
    BufferState log(Verbosity lvl, std::string_view s) override
    {
        return parent->log(lvl, s);
    }
    BufferState logEI(const ErrorInfo & ei) override
    {
        return parent->logEI(ei);
    }
    BufferState startActivityImpl(
        ActivityId act,
        Verbosity lvl,
        ActivityType type,
        const std::string & s,
        const Fields & fields,
        ActivityId parent
    ) override
    {
        return this->parent->startActivityImpl(act, lvl, type, s, fields, parent);
    }
    BufferState stopActivityImpl(ActivityId act) override
    {
        return parent->stopActivityImpl(act);
    }
    BufferState resultImpl(ActivityId act, ResultType type, const Fields & fields) override
    {
        return parent->resultImpl(act, type, fields);
    }
};

/**
 * A variadic template that does nothing.
 *
 * Useful to call a function with each argument in a parameter pack.
 */
struct nop
{
    template<typename... T> nop(T...)
    { }
};

class Activity
{
    Logger * logger;
    ActivityId id;

    explicit Activity(Logger & logger);

public:
    Activity(Activity && other) : logger(nullptr), id(0)
    {
        swap(other);
    }

    Activity & operator=(Activity && other)
    {
        Activity(std::move(other)).swap(*this);
        return *this;
    }

    Activity(const Activity & act) = delete;
    Activity & operator=(const Activity & act) = delete;

    ~Activity();

    Logger & getLogger() const
    {
        return *logger;
    }

    void swap(Activity & other)
    {
        std::swap(logger, other.logger);
        std::swap(id, other.id);
    }

    Activity addChild(
        Verbosity level,
        ActivityType type,
        const std::string & s = "",
        const Logger::Fields & fields = {}
    ) const
    {
        return logger->startActivity(level, type, s, fields, this);
    }

    Logger::BufferState progress(
        uint64_t done = 0, uint64_t expected = 0, uint64_t running = 0, uint64_t failed = 0
    ) const
    {
        return result(resProgress, done, expected, running, failed);
    }

    Logger::BufferState setExpected(ActivityType type2, uint64_t expected) const
    {
        return result(resSetExpected, type2, expected);
    }

    template<typename... Args>
    Logger::BufferState result(ResultType type, const Args &... args) const
    {
        Logger::Fields fields;
        nop{(fields.emplace_back(Logger::Field(args)), 1)...};
        return result(type, fields);
    }

    Logger::BufferState result(ResultType type, const Logger::Fields & fields) const
    {
        return logger->resultImpl(id, type, fields);
    }

    friend class Logger;
};

extern Logger * logger;

Logger * makeSimpleLogger(bool printBuildLogs = true);

Logger * makeJSONLogger(Logger & prevLogger);

namespace detail {
extern Verbosity verbosity;
}

inline Verbosity getVerbosity()
{
    return detail::verbosity;
}

/**
 * suppress msgs > this
 */
void setVerbosity(Verbosity v);

extern LoggerSettings loggerSettings;

#define ACTIVITY_PROGRESS(act, ...)                                                     \
    do {                                                                                \
        auto && _lix_act = (act);                                                       \
        if (_lix_act.progress(__VA_ARGS__) == ::nix::Logger::BufferState::NeedsFlush) { \
            LIX_TRY_AWAIT(_lix_act.getLogger().flush());                                \
        }                                                                               \
    } while (0)
#define ACTIVITY_RESULT(act, ...)                                                     \
    do {                                                                              \
        auto && _lix_act = (act);                                                     \
        if (_lix_act.result(__VA_ARGS__) == ::nix::Logger::BufferState::NeedsFlush) { \
            LIX_TRY_AWAIT(_lix_act.getLogger().flush());                              \
        }                                                                             \
    } while (0)
#define ACTIVITY_SET_EXPECTED(act, ...)                                                    \
    do {                                                                                   \
        auto && _lix_act = (act);                                                          \
        if (_lix_act.setExpected(__VA_ARGS__) == ::nix::Logger::BufferState::NeedsFlush) { \
            LIX_TRY_AWAIT(_lix_act.getLogger().flush());                                   \
        }                                                                                  \
    } while (0)

#define ACTIVITY_PROGRESS_SYNC(aio, act, ...)                                           \
    do {                                                                                \
        auto && _lix_act = (act);                                                       \
        if (_lix_act.progress(__VA_ARGS__) == ::nix::Logger::BufferState::NeedsFlush) { \
            (aio).blockOn(_lix_act.getLogger().flush());                                \
        }                                                                               \
    } while (0)
#define ACTIVITY_RESULT_SYNC(aio, act, ...)                                           \
    do {                                                                              \
        auto && _lix_act = (act);                                                     \
        if (_lix_act.result(__VA_ARGS__) == ::nix::Logger::BufferState::NeedsFlush) { \
            (aio).blockOn(_lix_act.getLogger().flush());                              \
        }                                                                             \
    } while (0)
#define ACTIVITY_SET_EXPECTED_SYNC(aio, act, ...)                                          \
    do {                                                                                   \
        auto && _lix_act = (act);                                                          \
        if (_lix_act.setExpected(__VA_ARGS__) == ::nix::Logger::BufferState::NeedsFlush) { \
            (aio).blockOn(_lix_act.getLogger().flush());                                   \
        }                                                                                  \
    } while (0)

// NOTE: unlike activity progress updates we *do not* flush buffers for "normal"
// messages. the largest producers or log items are builds (which report logs as
// activity results), the curl thread (which can only wait after we have reached
// a buffer watermark, not actually flush it due to kj limitations), debug level
// log messages (which are not latency-sensitive), and interactive use (which we
// only ever run with a logger that writes directly to stderr). we have tried to
// add buffer flushing to these log macros, but it turned out to be *incredibly*
// invasive in many places to outright impossible in some, such as logError in a
// catch block (because c++ doesn't allow awaits in catch blocks). fucking mess.

/**
 * Print a message with the standard ErrorInfo format.
 * In general, use these 'log' macros for reporting problems that may require user
 * intervention or that need more explanation.  Use the 'print' macros for more
 * lightweight status messages.
 */
#define logErrorInfo(level, errorInfo...)                    \
    do {                                                     \
        if ((level) <= ::nix::detail::verbosity) {           \
            (void) ::nix::logger->logEI((level), errorInfo); \
        }                                                    \
    } while (0)

#define logError(errorInfo...) logErrorInfo(::nix::lvlError, errorInfo)
#define logWarning(errorInfo...) logErrorInfo(::nix::lvlWarn, errorInfo)

/**
 * Print a string message if the current log level is at least the specified
 * level. Note that this has to be implemented as a macro to ensure that the
 * arguments are evaluated lazily. The format string *must* be a literal.
 */
#define printMsgUsing(loggerParam, level, fs, args...)                                                 \
    do {                                                                                               \
        auto _lix_logger_print_lvl = level;                                                            \
        const char * _lix_format = []<size_t N>(const char (&_lix_fs)[N]) { return _lix_fs; }(fs);     \
        if (_lix_logger_print_lvl <= ::nix::detail::verbosity) {                                       \
            (void) loggerParam->log(_lix_logger_print_lvl, ::nix::HintFmt(_lix_format, ##args).str()); \
        }                                                                                              \
    } while (0)
#define printMsg(level, fs, args...) printMsgUsing(::nix::logger, level, fs, ##args)

#define printWarning(fs, args...) printMsg(::nix::lvlWarn, fs, ##args)
#define printError(fs, args...) printMsg(::nix::lvlError, fs, ##args)
#define printNotice(fs, args...) printMsg(::nix::lvlNotice, fs, ##args)
#define printInfo(fs, args...) printMsg(::nix::lvlInfo, fs, ##args)
#define printTalkative(fs, args...) printMsg(::nix::lvlTalkative, fs, ##args)
#define printChatty(fs, args...) printMsg(::nix::lvlChatty, fs, ##args)
#define printDebug(fs, args...) printMsg(::nix::lvlDebug, fs, ##args)
#define printVomit(fs, args...) printMsg(::nix::lvlVomit, fs, ##args)

#define LOG_ERROR_INFO(level, errorInfo...)                                                           \
    do {                                                                                              \
        if ((level) <= ::nix::detail::verbosity) {                                                    \
            if (::nix::logger->logEI((level), errorInfo) == ::nix::Logger::BufferState::NeedsFlush) { \
                LIX_TRY_AWAIT(::nix::logger->flush());                                                \
            }                                                                                         \
        }                                                                                             \
    } while (0)
#define LOG_ERROR(errorInfo...) LOG_ERROR_INFO(::nix::lvlError, errorInfo)
#define LOG_WARNING(errorInfo...) LOG_ERROR_INFO(::nix::lvlWarn, errorInfo)

/**
 * Print a string message if the current log level is at least the specified
 * level, like `printMsgUsing`. This variant requires a coroutine to compile
 * correctly, and it uses this constraint to flush logger buffers when full.
 */
#define PRINT_MSG_USING(loggerParam, level, fs, args...)                                           \
    do {                                                                                           \
        auto _lix_logger_print_lvl = level;                                                        \
        const char * _lix_format = []<size_t N>(const char (&_lix_fs)[N]) { return _lix_fs; }(fs); \
        if (_lix_logger_print_lvl <= ::nix::detail::verbosity) {                                   \
            if (loggerParam->log(_lix_logger_print_lvl, ::nix::HintFmt(_lix_format, ##args).str()) \
                == ::nix::Logger::BufferState::NeedsFlush)                                         \
            {                                                                                      \
                LIX_TRY_AWAIT(loggerParam->flush());                                               \
            }                                                                                      \
        }                                                                                          \
    } while (0)
#define PRINT_MSG(level, fs, args...) PRINT_MSG_USING(::nix::logger, level, fs, ##args)

#define PRINT_ERROR(fs, args...) PRINT_MSG(::nix::lvlError, fs, ##args)
#define PRINT_INFO(fs, args...) PRINT_MSG(::nix::lvlInfo, fs, ##args)
#define PRINT_TALKATIVE(fs, args...) PRINT_MSG(::nix::lvlTalkative, fs, ##args)
#define PRINT_CHATTY(fs, args...) PRINT_MSG(::nix::lvlChatty, fs, ##args)
#define PRINT_DEBUG(fs, args...) PRINT_MSG(::nix::lvlDebug, fs, ##args)
#define PRINT_VOMIT(fs, args...) PRINT_MSG(::nix::lvlVomit, fs, ##args)

#define printTaggedWarning(fs, args...) \
    printWarning(ANSI_WARNING "warning:" ANSI_NORMAL " " fs, ##args)

void writeLogsToStderr(std::string_view s);

/** Logs a fatal message as loudly as possible. This will go into syslog as well as stderr.
 * The purpose of this function is making failures with redirected stderr louder. */
void logFatal(std::string const & s);

/**
 * @param source A noun phrase describing the source of the message, e.g. "the builder".
 */
std::optional<JSON> parseJSONMessage(const std::string & msg, std::string_view source);

/**
 * @param source A noun phrase describing the source of the message, e.g. "the builder".
 */
[[nodiscard]]
std::optional<Logger::BufferState> handleJSONLogMessage(
    JSON & json,
    const Activity & act,
    std::map<ActivityId, Activity> & activities,
    std::string_view source
);

/**
 * @param source A noun phrase describing the source of the message, e.g. "the builder".
 */
[[nodiscard]]
std::optional<Logger::BufferState> handleJSONLogMessage(
    const std::string & msg,
    const Activity & act,
    std::map<ActivityId, Activity> & activities,
    std::string_view source
);

/**
 * Split a log stream into lines, processing carriage returns (`\r`) as a terminal would.
 */
class LogLineSplitter
{
    std::string line;
    size_t pos = 0;

public:
    /**
     * Feeds some input to the splitter and returns the first full line or `nullopt` if
     * there is no complete line in the buffer yet. If any input remains `input` is set
     * to the unconsumed data and `feed` should be called again until `input` is empty.
     * If this function returns `nullopt` it guarantees that `input` is fully consumed.
     */
    std::optional<std::string> feed(std::string_view & input);

    /**
     * Clear the line buffer and return its current contents.
     */
    std::string finish();
};
}
