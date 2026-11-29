#include "frontend/driver.hpp"
#include "frontend/lexer.hpp"
#include "frontend/rd_parser.hpp"
namespace myb {
Driver::Driver(SourceManager &sources, SourceId source)
    : sources_(sources), source_(source), factory_(sources.failure()) {}
Driver::~Driver() noexcept = default;
std::unique_ptr<AstProgram> Driver::parse() {
    // 分析器借用源码记录；解析期间不修改 SourceManager，源码字节视图保持有效。
    Lexer lexer(sources_.get(source_).bytes, source_, sources_.failure());
    RdParser parser(lexer, factory_, sources_.failure(), source_);
    return parser.parse_program();
}
} // namespace myb
