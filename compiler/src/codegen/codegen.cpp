#include "debug_info.hpp"

#include "stalium/codegen/codegen.hpp"

#include <algorithm>
#include <bit>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace stalium::codegen {
namespace {

using hir::ExprKind;
using hir::Id;
using hir::StructuralKind;
using hir::Type;

constexpr std::string_view hexDigits = "0123456789ABCDEF";

std::string float_constant(double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    std::string result = "0x";
    for (int shift = 60; shift >= 0; shift -= 4) {
        result.push_back(hexDigits[(bits >> shift) & 0xF]);
    }
    return result;
}

std::string_view llvm_builtin_type(Type type) {
    switch (type) {
    case Type::Int:
    case Type::UInt64:
        return "i64";
    case Type::Int8:
    case Type::UInt8:
        return "i8";
    case Type::Int16:
    case Type::UInt16:
        return "i16";
    case Type::Int32:
    case Type::UInt32:
        return "i32";
    case Type::Float32:
        return "float";
    case Type::Float64:
        return "double";
    case Type::Char:
        return "i32";
    case Type::Bool:
        return "i1";
    case Type::String:
    case Type::IntArray:
    case Type::NullableString:
    case Type::NullableIntArray:
    case Type::StringIntMap:
    case Type::StringSet:
    case Type::NullableStringIntMap:
    case Type::NullableStringSet:
    case Type::IntTask:
    case Type::TaskGroup:
    case Type::ScopedTask:
    case Type::NativeThread:
        return "ptr";
    case Type::Unit:
    case Type::Never:
        return "void";
    case Type::IntOption:
        return "%st.option";
    case Type::IntStringResult:
        return "%st.result";
    case Type::Error:
        throw std::logic_error("cannot emit an invalid type");
    }
    throw std::logic_error("unknown HIR type");
}

std::string_view binary_instruction(std::string_view op, bool isUnsigned) {
    if (op == "+") {
        return "add";
    }
    if (op == "-") {
        return "sub";
    }
    if (op == "*") {
        return "mul";
    }
    if (op == "&") {
        return "and";
    }
    if (op == "^") {
        return "xor";
    }
    if (op == "|") {
        return "or";
    }
    if (op == "==") {
        return "icmp eq";
    }
    if (op == "!=") {
        return "icmp ne";
    }
    if (op == "<") {
        return isUnsigned ? "icmp ult" : "icmp slt";
    }
    if (op == "<=") {
        return isUnsigned ? "icmp ule" : "icmp sle";
    }
    if (op == ">") {
        return isUnsigned ? "icmp ugt" : "icmp sgt";
    }
    if (op == ">=") {
        return isUnsigned ? "icmp uge" : "icmp sge";
    }
    throw std::logic_error("unknown HIR operator");
}

std::string_view float_instruction(std::string_view op) {
    if (op == "+") {
        return "fadd";
    }
    if (op == "-") {
        return "fsub";
    }
    if (op == "*") {
        return "fmul";
    }
    if (op == "/") {
        return "fdiv";
    }
    if (op == "%") {
        return "frem";
    }
    if (op == "==") {
        return "fcmp oeq";
    }
    if (op == "!=") {
        return "fcmp une";
    }
    if (op == "<") {
        return "fcmp olt";
    }
    if (op == "<=") {
        return "fcmp ole";
    }
    if (op == ">") {
        return "fcmp ogt";
    }
    if (op == ">=") {
        return "fcmp oge";
    }
    throw std::logic_error("unknown floating-point operator");
}

class Emitter {
  public:
    Emitter(std::ostream &out, const mir::Module &module, Sources sources)
        : out_(out), module_(module), debug_(sources) {}

    void emit(Id entry) {
        emit_output_support();
        for (const auto &function : module_.functions) {
            suspensions_.push_back(suspension_count(function));
        }
        for (const auto &function : module_.functions) {
            emit_aggregate_layout(function.signature.result);
            for (const auto type : function.signature.locals) {
                emit_aggregate_layout(type);
            }
        }
        for (const auto &expr : module_.expressions) {
            emit_aggregate_layout(expr.type);
        }
        emit_collection_metadata();
        emit_integer_division();
        emit_integer_shifts();
        emit_integer_power();
        emit_class_layouts();
        emit_dispatch_functions();
        emit_type_tests();
        std::set<Id> callableTargets;
        for (Id id = 0; id < module_.expressions.size(); ++id) {
            const auto &expr = module_.expressions[id];
            if (expr.kind == ExprKind::String) {
                string_constant(id, expr.text);
            } else if ((expr.kind == ExprKind::Lambda ||
                        expr.kind == ExprKind::FunctionReference) &&
                       callableTargets.insert(expr.target).second) {
                emit_callable(expr);
            }
        }
        for (Id id = 0; id < module_.functions.size(); ++id) {
            const auto &compiled = module_.functions[id];
            if (compiled.signature.foreignC) {
                foreign_declaration(compiled.signature);
                continue;
            }
            function(id, compiled);
        }
        out_ << "\ndefine i32 @main() {\nentry:\n"
                "  %runtime = call ptr @stalium_runtime_v1_create_moving()\n"
                "  %ready = icmp ne ptr %runtime, null\n"
                "  br i1 %ready, label %run, label %trap\n"
                "trap:\n"
                "  call void @llvm.trap()\n"
                "  unreachable\n"
                "run:\n";
        if (module_.functions[entry].signature.asynchronous) {
            out_ << "  %task = call ptr @st_task_create" << entry
                 << "(ptr %runtime)\n"
                    "  %cached = call ptr @stalium_runtime_v1_task_await_typed(ptr %runtime, ptr "
                    "%task)\n"
                    "  %value = call ptr @st_require_pointer(ptr %cached)\n";
            if (module_.functions[entry].signature.result == Type::Int) {
                out_ << "  %result = load i64, ptr %value\n  %status = trunc i64 %result to i32\n";
            }
            out_ << "  call void @stalium_runtime_v1_destroy(ptr %runtime)\n  ret i32 "
                 << (module_.functions[entry].signature.result == Type::Int ? "%status" : "0")
                 << '\n';
        } else if (module_.functions[entry].signature.result == Type::Unit) {
            out_ << "  call void @st_fn" << entry
                 << "(ptr %runtime)\n"
                    "  call void @stalium_runtime_v1_destroy(ptr %runtime)\n"
                    "  ret i32 0\n";
        } else {
            out_ << "  %result = call i64 @st_fn" << entry
                 << "(ptr %runtime)\n"
                    "  call void @stalium_runtime_v1_destroy(ptr %runtime)\n"
                    "  %status = trunc i64 %result to i32\n  ret i32 %status\n";
        }
        out_ << "}\n";
        debug_.emit(out_);
    }

  private:
    std::string llvm_type(Type type) const {
        if (hir::is_managed_reference(type, module_.types, module_.nominalTypes)) {
            return "ptr";
        }
        const auto storage = hir::storage_type(type, module_.nominalTypes);
        if (hir::task_payload(storage, module_.types)) {
            return "ptr";
        }
        if (const auto *shape = module_.types.find(
                hir::native_nullable_payload(storage, module_.types, module_.nominalTypes)
                    .value_or(storage));
            shape && shape->shape.kind == hir::StructuralKind::Function) {
            return "{ ptr, ptr }";
        }
        if (storage != Type::IntOption && storage != Type::IntStringResult &&
            (hir::option_payload(storage, module_.types) ||
             hir::result_value(storage, module_.types) ||
             !hir::enum_cases(storage, module_.types, module_.nominalTypes).empty())) {
            return "%st.aggregate." + std::to_string(static_cast<std::uint32_t>(storage));
        }
        return std::string(llvm_builtin_type(storage));
    }

    void emit_aggregate_layout(Type type) {
        type = hir::storage_type(type, module_.nominalTypes);
        if (!emittedLayouts_.insert(type).second) {
            return;
        }
        auto cases = hir::enum_cases(type, module_.types, module_.nominalTypes);
        std::vector<hir::EnumCase> variantCases;
        auto tagType = Type::Int;
        if (const auto option = hir::option_payload(type, module_.types)) {
            variantCases = {{.tag = 1, .payload = {*option}}, {.tag = 0}};
        } else if (const auto result = hir::result_value(type, module_.types)) {
            variantCases = {
                {.tag = 1, .payload = {*result}},
                {.tag = 0, .payload = {hir::result_error(type, module_.types).value()}}};
        }
        if (!variantCases.empty()) {
            cases = variantCases;
            tagType = Type::Bool;
        }
        if (cases.empty()) {
            return;
        }
        for (const auto &item : cases) {
            for (const auto field : item.payload) {
                emit_aggregate_layout(field);
            }
        }
        if (type != Type::IntOption && type != Type::IntStringResult) {
            out_ << llvm_type(type) << " = type { " << llvm_type(tagType);
            for (const auto &item : cases) {
                for (const auto field : item.payload) {
                    out_ << ", " << llvm_type(field);
                }
            }
            out_ << " }\n";
        }
        if (mir::managed_paths(module_, type).empty()) {
            emit_aggregate_equality(type, tagType, cases);
        }
    }

    static std::string equality_symbol(Type type) {
        return "@st_equal" + std::to_string(static_cast<std::uint32_t>(type));
    }

    std::string equal_value(Type type, std::string_view left, std::string_view right) {
        type = hir::storage_type(type, module_.nominalTypes);
        const auto result = temporary();
        out_ << "  " << result << " = ";
        if (hir::is_native_algebraic(type, module_.types, module_.nominalTypes)) {
            const auto layout = llvm_type(type);
            out_ << "call i1 " << equality_symbol(type) << '(' << layout << ' ' << left << ", "
                 << layout << ' ' << right << ")\n";
        } else if (type == Type::String || type == Type::NullableString) {
            out_ << "call i1 @st_string_equal(ptr " << left << ", ptr " << right << ")\n";
        } else {
            const auto op = type == Type::Float32 || type == Type::Float64 ? "fcmp oeq" : "icmp eq";
            out_ << op << ' ' << llvm_type(type) << ' ' << left << ", " << right << '\n';
        }
        return result;
    }

    void emit_aggregate_equality(Type type, Type tagType, std::span<const hir::EnumCase> cases) {
        nextTemp_ = 0;
        const auto layout = llvm_type(type);
        const auto tagLayout = llvm_type(tagType);
        out_ << "define internal i1 " << equality_symbol(type) << '(' << layout << " %left, "
             << layout << " %right) {\nentry:\n";
        const auto leftTag = extract_field(type, "%left", 0);
        const auto rightTag = extract_field(type, "%right", 0);
        const auto sameTag = equal_value(tagType, leftTag, rightTag);
        out_ << "  br i1 " << sameTag << ", label %select_case, label %different\n"
             << "select_case:\n  switch " << tagLayout << ' ' << leftTag
             << ", label %different [\n";
        for (Id index = 0; index < cases.size(); ++index) {
            out_ << "    " << tagLayout << ' ' << cases[index].tag << ", label %case" << index
                 << '\n';
        }
        out_ << "  ]\ndifferent:\n  ret i1 false\n";
        Id field = 1;
        for (Id index = 0; index < cases.size(); ++index) {
            out_ << "case" << index << ":\n";
            std::string equal = "true";
            for (const auto payload : cases[index].payload) {
                const auto left = extract_field(type, "%left", field);
                const auto right = extract_field(type, "%right", field++);
                const auto match = equal_value(payload, left, right);
                const auto both = temporary();
                out_ << "  " << both << " = and i1 " << equal << ", " << match << '\n';
                equal = both;
            }
            out_ << "  ret i1 " << equal << '\n';
        }
        out_ << "}\n";
    }

    void emit_integer_division() {
        out_ << "declare void @llvm.trap()\n";
        for (const std::string_view instruction : {"sdiv", "srem", "udiv", "urem"}) {
            out_ << "define internal i64 @st_" << instruction
                 << "(i64 %left, i64 %right) {\n"
                    "entry:\n"
                    "  %zero = icmp eq i64 %right, 0\n"
                    "  br i1 %zero, label %trap, label %compute\n"
                    "trap:\n"
                    "  call void @llvm.trap()\n"
                    "  unreachable\n"
                    "compute:\n";
            if (instruction.starts_with("s")) {
                out_ << "  %min = icmp eq i64 %left, -9223372036854775808\n"
                        "  %negative = icmp eq i64 %right, -1\n"
                        "  %overflow = and i1 %min, %negative\n"
                        "  %divisor = select i1 %overflow, i64 1, i64 %right\n";
            }
            out_ << "  %result = " << instruction << " i64 %left, "
                 << (instruction.starts_with("s") ? "%divisor" : "%right")
                 << "\n"
                    "  ret i64 %result\n"
                    "}\n";
        }
    }

    void emit_integer_shifts() {
        for (const std::string_view instruction : {"shl", "ashr", "lshr"}) {
            out_ << "define internal i64 @st_" << instruction
                 << "(i64 %value, i64 %count, i64 %width) {\n"
                    "entry:\n"
                    "  %valid = icmp ult i64 %count, %width\n"
                    "  br i1 %valid, label %accepted, label %trap\n"
                    "trap:\n"
                    "  call void @llvm.trap()\n"
                    "  unreachable\n"
                    "accepted:\n"
                    "  %result = "
                 << instruction
                 << " i64 %value, %count\n"
                    "  ret i64 %result\n"
                    "}\n";
        }
    }

    void emit_integer_power() {
        out_ << R"ir(define internal i64 @st_pow(i64 %base, i64 %exponent, i1 %signed) {
entry:
  %negative = icmp slt i64 %exponent, 0
  %invalid = and i1 %signed, %negative
  br i1 %invalid, label %trap, label %loop
trap:
  call void @llvm.trap()
  unreachable
loop:
  %factor = phi i64 [ %base, %entry ], [ %square, %step ]
  %remaining = phi i64 [ %exponent, %entry ], [ %rest, %step ]
  %total = phi i64 [ 1, %entry ], [ %next, %step ]
  %done = icmp eq i64 %remaining, 0
  br i1 %done, label %finish, label %step
step:
  %low = and i64 %remaining, 1
  %odd = icmp ne i64 %low, 0
  %product = mul i64 %total, %factor
  %next = select i1 %odd, i64 %product, i64 %total
  %square = mul i64 %factor, %factor
  %rest = lshr i64 %remaining, 1
  br label %loop
finish:
  ret i64 %total
}
)ir";
    }

    void emit_output_support() {
        out_ << R"ir(%st.string = type { i64, [0 x i8] }
%st.option = type { i1, i64 }
%st.result = type { i1, i64, ptr }
declare ptr @stalium_runtime_v1_create_moving()
declare void @stalium_runtime_v1_destroy(ptr)
declare void @llvm.experimental.stackmap(i64, i32, ...)
declare ptr @llvm.stacksave.p0()
declare void @llvm.stackrestore.p0(ptr)
declare ptr @stalium_runtime_v1_gc_array(ptr, i64, i64, ptr, i64)
declare ptr @stalium_runtime_v1_gc_table(ptr, i64, i64, ptr, i64, ptr)
declare i32 @stalium_runtime_v1_table_put(ptr, ptr, ptr, ptr)
declare ptr @stalium_runtime_v1_table_find(ptr, ptr)
declare i64 @stalium_runtime_v1_table_length(ptr)
declare ptr @stalium_runtime_v1_gc_object(ptr, i64, ptr, i64)
declare void @stalium_runtime_v1_gc_write_barrier(ptr, ptr)
declare i32 @stalium_runtime_v1_gc_push_moving(ptr, ptr, i64)
declare void @stalium_runtime_v1_gc_pop(ptr)
declare ptr @stalium_runtime_v1_task_create_relocatable(ptr, ptr, i64, i64, i64, ptr, i64)
declare ptr @stalium_runtime_v1_task_frame(ptr)
declare ptr @stalium_runtime_v1_task_roots(ptr)
declare ptr @stalium_runtime_v1_task_typed_result(ptr, ptr)
declare ptr @stalium_runtime_v1_task_await_typed(ptr, ptr)
declare i32 @stalium_runtime_v1_with_task_group(ptr, ptr, ptr, ptr)
declare ptr @stalium_runtime_v1_group_spawn(ptr, ptr, ptr, i64)
declare ptr @stalium_runtime_v1_group_join(ptr, ptr, ptr)
declare i32 @stalium_runtime_v1_group_cancel(ptr, ptr)
declare i32 @stalium_runtime_v1_is_cancelled(ptr)
declare ptr @stalium_runtime_v1_thread_start(ptr, ptr, i64)
declare ptr @stalium_runtime_v1_thread_join(ptr, ptr)
declare ptr @stalium_runtime_v1_async_read_byte(ptr, ptr, i64)
declare ptr @stalium_runtime_v1_async_sleep(ptr, i64)
declare i32 @putchar(i32)
declare i32 @puts(ptr)
declare i32 @memcmp(ptr, ptr, i64)
declare i32 @printf(ptr, ...)
@.intfmt = private unnamed_addr constant [6 x i8] c"%lld\0A\00"
@.uintfmt = private unnamed_addr constant [6 x i8] c"%llu\0A\00"
@.floatfmt = private unnamed_addr constant [7 x i8] c"%.17g\0A\00"
@.true = private unnamed_addr constant [5 x i8] c"true\00"
@.false = private unnamed_addr constant [6 x i8] c"false\00"

define internal ptr @st_require_pointer(ptr %pointer) {
entry:
  %valid = icmp ne ptr %pointer, null
  br i1 %valid, label %success, label %trap
trap:
  call void @llvm.trap()
  unreachable
success:
  ret ptr %pointer
}

define internal void @st_require_success(i32 %status) {
entry:
  %valid = icmp ne i32 %status, 0
  br i1 %valid, label %success, label %trap
trap:
  call void @llvm.trap()
  unreachable
success:
  ret void
}

define internal void @st_array_check(ptr %array, i64 %index) {
entry:
  %length = load i64, ptr %array
  %valid = icmp ult i64 %index, %length
  br i1 %valid, label %read, label %trap
trap:
  call void @llvm.trap()
  unreachable
read:
  ret void
}

define internal void @st_print_string(ptr %string) {
entry:
  %length = load i64, ptr %string
  %bytes = getelementptr %st.string, ptr %string, i32 0, i32 1
  br label %loop
loop:
  %index = phi i64 [0, %entry], [%next, %byte]
  %done = icmp eq i64 %index, %length
  br i1 %done, label %end, label %byte
byte:
  %address = getelementptr i8, ptr %bytes, i64 %index
  %value = load i8, ptr %address
  %output = zext i8 %value to i32
  call i32 @putchar(i32 %output)
  %next = add i64 %index, 1
  br label %loop
end:
  call i32 @putchar(i32 10)
  ret void
}

define internal i1 @st_string_equal(ptr %left, ptr %right) {
entry:
  %samePointer = icmp eq ptr %left, %right
  br i1 %samePointer, label %identical, label %check_null
identical:
  ret i1 true
check_null:
  %leftNull = icmp eq ptr %left, null
  %rightNull = icmp eq ptr %right, null
  %null = or i1 %leftNull, %rightNull
  br i1 %null, label %different, label %lengths
lengths:
  %leftLength = load i64, ptr %left
  %rightLength = load i64, ptr %right
  %sameLength = icmp eq i64 %leftLength, %rightLength
  br i1 %sameLength, label %compare, label %different
compare:
  %leftBytes = getelementptr %st.string, ptr %left, i32 0, i32 1
  %rightBytes = getelementptr %st.string, ptr %right, i32 0, i32 1
  %result = call i32 @memcmp(ptr %leftBytes, ptr %rightBytes, i64 %leftLength)
  %same = icmp eq i32 %result, 0
  ret i1 %same
different:
  ret i1 false
}

define internal void @st_print_char(i32 %scalar) {
entry:
  %ascii = icmp ult i32 %scalar, 128
  br i1 %ascii, label %single, label %wide
single:
  call i32 @putchar(i32 %scalar)
  br label %end
wide:
  %two = icmp ult i32 %scalar, 2048
  %three = icmp ult i32 %scalar, 65536
  %largeShift = select i1 %three, i32 12, i32 18
  %shift = select i1 %two, i32 6, i32 %largeShift
  %largePrefix = select i1 %three, i32 224, i32 240
  %prefix = select i1 %two, i32 192, i32 %largePrefix
  %leadingBits = lshr i32 %scalar, %shift
  %leading = or i32 %prefix, %leadingBits
  call i32 @putchar(i32 %leading)
  br label %continuation
continuation:
  %previous = phi i32 [%shift, %wide], [%remaining, %continuation]
  %remaining = sub i32 %previous, 6
  %shifted = lshr i32 %scalar, %remaining
  %bits = and i32 %shifted, 63
  %output = or i32 %bits, 128
  call i32 @putchar(i32 %output)
  %last = icmp eq i32 %remaining, 0
  br i1 %last, label %end, label %continuation
end:
  call i32 @putchar(i32 10)
  ret void
}
)ir";
    }

    void string_constant(Id id, std::string_view value) {
        const auto length = value.size();
        out_ << "@.str" << id << " = private unnamed_addr constant { i64, [" << length
             << " x i8] } { i64 " << length << ", [" << length << " x i8] c\"";
        for (const char character : value) {
            const auto byte = static_cast<unsigned char>(character);
            out_ << '\\' << hexDigits[byte >> 4] << hexDigits[byte & 15];
        }
        out_ << "\" }\n";
    }

    std::optional<Type> collection_argument(Type type, StructuralKind kind, Id index = 0) const {
        return hir::collection_argument(type, module_.types, kind, index);
    }

    std::string storage_size(Type type) const {
        return "ptrtoint (ptr getelementptr (" + llvm_type(type) + ", ptr null, i32 1) to i64)";
    }

    static std::string table_equality_symbol(Type key) {
        return "@st_key_equal" + std::to_string(static_cast<std::uint32_t>(key));
    }

    static std::string collection_offsets(Type type) {
        return "@.collection_refs" + std::to_string(static_cast<std::uint32_t>(type));
    }

    void emit_collection_metadata() {
        std::set<Type> keys;
        std::set<Type> values;
        for (const auto &function : module_.functions) {
            if (function.signature.asynchronous) {
                values.insert(function.signature.result);
            }
        }
        for (const auto &expr : module_.expressions) {
            if (expr.kind == ExprKind::ArrayLiteral) {
                values.insert(collection_argument(expr.type, StructuralKind::Array).value());
            } else if (expr.kind == ExprKind::MapLiteral) {
                keys.insert(collection_argument(expr.type, StructuralKind::Map).value());
                values.insert(collection_argument(expr.type, StructuralKind::Map, 1).value());
            } else if (expr.kind == ExprKind::SetLiteral) {
                keys.insert(collection_argument(expr.type, StructuralKind::Set).value());
            }
        }
        for (const auto key : keys) {
            emit_aggregate_layout(key);
            const auto layout = llvm_type(key);
            nextTemp_ = 0;
            out_ << "define internal zeroext i1 " << table_equality_symbol(key)
                 << "(ptr %a, ptr %b) {\nentry:\n"
                 << "  %left = load " << layout << ", ptr %a\n"
                 << "  %right = load " << layout << ", ptr %b\n";
            const auto equal = equal_value(key, "%left", "%right");
            out_ << "  ret i1 " << equal << "\n}\n";
        }
        for (const auto value : values) {
            emit_aggregate_layout(value);
            const auto references = mir::managed_paths(module_, value);
            if (references.empty()) {
                continue;
            }
            out_ << collection_offsets(value) << " = private constant [" << references.size()
                 << " x i64] [";
            for (Id index = 0; index < references.size(); ++index) {
                out_ << (index == 0 ? "" : ", ") << "i64 ptrtoint (ptr getelementptr ("
                     << llvm_type(value) << ", ptr null, i32 0";
                for (const auto field : references[index]) {
                    out_ << ", i32 " << field;
                }
                out_ << ") to i64)";
            }
            out_ << "]\n";
        }
    }

    static std::string class_layout(Id nominal) {
        return "%st.class" + std::to_string(nominal);
    }

    mir::RootPaths reference_fields(const std::vector<hir::NativeClassField> &fields) const {
        mir::RootPaths references;
        for (Id index = 0; index < fields.size(); ++index) {
            for (const auto &leaf : mir::managed_paths(module_, fields[index].type)) {
                mir::RootPath path{index + 1};
                path.insert(path.end(), leaf.begin(), leaf.end());
                references.push_back(std::move(path));
            }
        }
        return references;
    }

    void emit_class_layouts() {
        for (Id id = 0; id < module_.nominalTypes.size(); ++id) {
            const auto &nominal = module_.nominalTypes[id];
            const auto &fields = nominal.nativeFields;
            if (!fields || !nominal.genericParameters.empty()) {
                continue;
            }
            for (const auto &field : *fields) {
                emit_aggregate_layout(field.type);
            }
            const auto layout = class_layout(id);
            out_ << layout << " = type { i64";
            for (Id index = 0; index < fields->size(); ++index) {
                out_ << ", " << llvm_type((*fields)[index].type);
            }
            out_ << " }\n";
            const auto references = reference_fields(*fields);
            if (references.empty()) {
                continue;
            }
            out_ << "@.refs" << id << " = private constant [" << references.size() << " x i64] [";
            for (Id index = 0; index < references.size(); ++index) {
                out_ << (index == 0 ? "" : ", ") << "i64 ptrtoint (ptr getelementptr (" << layout
                     << ", ptr null, i32 0";
                for (const auto field : references[index]) {
                    out_ << ", i32 " << field;
                }
                out_ << ") to i64)";
            }
            out_ << "]\n";
        }
    }

    std::string field_address(Id nominal, Id slot, std::string_view receiver) {
        const auto address = temporary();
        out_ << "  " << address << " = getelementptr inbounds " << class_layout(nominal) << ", ptr "
             << receiver << ", i32 0, i32 " << slot + 1 << '\n';
        return address;
    }

    std::string load_field(Id nominal, Id slot, std::string_view receiver) {
        const auto address = field_address(nominal, slot, receiver);
        const auto type = (*module_.nominalTypes[nominal].nativeFields)[slot].type;
        const auto result = temporary();
        out_ << "  " << result << " = load " << llvm_type(type) << ", ptr " << address << '\n';
        return result;
    }

    std::string field(const hir::Expr &expr) {
        const auto theObject = expr.operands.front();
        const auto nominal = *hir::nominal_id(module_.expressions[theObject].type);
        auto object = expression(theObject);
        if (expr.kind == ExprKind::AssignField) {
            const auto operand = expr.operands[1];
            const auto value = expression(operand);
            object = reload_expression(theObject, std::move(object));
            const auto address = field_address(nominal, expr.target, object);
            const auto type = module_.expressions[operand].type;
            out_ << "  store " << llvm_type(type) << ' ' << value << ", ptr " << address << '\n';
            if (!mir::managed_paths(module_, type).empty()) {
                out_ << "  call void @stalium_runtime_v1_gc_write_barrier(ptr %runtime, ptr "
                     << object << ")\n";
            }
            return {};
        }
        return load_field(nominal, expr.target, object);
    }

    std::string construct_class(const hir::Expr &expr) {
        const auto nominal = expr.target;
        const auto &types = *module_.nominalTypes[nominal].nativeFields;
        const auto count = reference_fields(types).size();
        const auto raw = temporary();
        allocation_stack_map();
        out_ << "  " << raw << " = call ptr @stalium_runtime_v1_gc_object(ptr %runtime, "
             << "i64 ptrtoint (ptr getelementptr (" << class_layout(nominal)
             << ", ptr null, i32 1) to i64), ptr "
             << (count == 0 ? "null" : "@.refs" + std::to_string(nominal)) << ", i64 " << count
             << ")\n";
        const auto result = checked_pointer(raw);
        out_ << "  store i64 " << nominal << ", ptr " << result << '\n';
        return result;
    }

    void initialize_class(const hir::Expr &expr) {
        auto object = expression(expr.operands.front());
        const auto nominal = expr.target;
        const auto &types = *module_.nominalTypes[nominal].nativeFields;
        Id initializer = 1;
        for (Id index = 0; index < types.size(); ++index) {
            if (!types[index].hasInitializer) {
                continue;
            }
            const auto type = types[index].type;
            const auto value = expression(expr.operands[initializer++]);
            object = reload_expression(expr.operands.front(), std::move(object));
            const auto address = field_address(nominal, index, object);
            out_ << "  store " << llvm_type(type) << ' ' << value << ", ptr " << address << '\n';
            if (!mir::managed_paths(module_, type).empty()) {
                out_ << "  call void @stalium_runtime_v1_gc_write_barrier(ptr %runtime, ptr "
                     << object << ")\n";
            }
        }
    }

    void emit_dispatch_functions() {
        for (Id id = 0; id < module_.expressions.size(); ++id) {
            const auto &expr = module_.expressions[id];
            if (expr.kind != ExprKind::MethodCall) {
                continue;
            }
            const auto result = llvm_type(expr.type);
            out_ << "\ndefine internal " << result << " @st_dispatch" << id
                 << "(ptr %runtime, ptr %self";
            for (Id index = 1; index < expr.operands.size(); ++index) {
                out_ << ", " << llvm_type(module_.expressions[expr.operands[index]].type) << " %arg"
                     << index;
            }
            out_ << ") {\nentry:\n  %class = load i64, ptr %self\n"
                    "  switch i64 %class, label %missing [\n";
            for (const auto &target : expr.dispatchTargets) {
                const auto nominal = *hir::nominal_id(target.receiver);
                out_ << "    i64 " << nominal << ", label %class" << nominal << '\n';
            }
            out_ << "  ]\nmissing:\n  call void @llvm.trap()\n  unreachable\n";
            for (const auto &target : expr.dispatchTargets) {
                const auto nominal = *hir::nominal_id(target.receiver);
                const auto &function = module_.functions[target.function].signature;
                out_ << "class" << nominal << ":\n  ";
                if (result != "void") {
                    out_ << "%value" << nominal << " = ";
                }
                out_ << "call " << result
                     << (function.asynchronous ? " @st_task_create" : " @st_fn") << target.function
                     << "(ptr %runtime, ptr %self";
                for (Id index = 1; index < expr.operands.size(); ++index) {
                    out_ << ", " << llvm_type(function.params[index]) << " %arg" << index;
                }
                out_ << ")\n  ret " << result;
                if (result != "void") {
                    out_ << " %value" << nominal;
                }
                out_ << '\n';
            }
            out_ << "}\n";
        }
    }

    void emit_type_tests() {
        std::set<Type> targets;
        for (const auto &expr : module_.expressions) {
            if (expr.kind == ExprKind::TypeTest && expr.text == "runtime-type") {
                targets.insert(*expr.typeOperand);
            }
        }
        for (const auto target : targets) {
            out_ << "\ndefine internal i1 @st_is" << *hir::nominal_id(target)
                 << "(ptr %self) {\nentry:\n  %null = icmp eq ptr %self, null\n"
                    "  br i1 %null, label %absent, label %lookup\nlookup:\n"
                    "  %class = load i64, ptr %self\n  switch i64 %class, label %absent [\n";
            for (Id id = 0; id < module_.nominalTypes.size(); ++id) {
                const auto candidate = hir::nominal_type(id);
                if (hir::is_native_class(candidate, module_.nominalTypes) &&
                    hir::is_reference_upcast(candidate, target, module_.nominalTypes)) {
                    out_ << "    i64 " << id << ", label %present\n";
                }
            }
            out_ << "  ]\nabsent:\n  ret i1 false\npresent:\n  ret i1 true\n}\n";
        }
    }

    static std::string gc_temporary(Id expression, Id leaf) {
        return "%gctmp" + std::to_string(expression) + '_' + std::to_string(leaf);
    }

    static std::string local_root(Id local, Id leaf, const mir::RootPath &path) {
        if (path.empty()) {
            return "%local" + std::to_string(local);
        }
        return "%gclocal" + std::to_string(local) + '_' + std::to_string(leaf);
    }

    bool has_root_frame() const {
        return rootCount_ != 0;
    }

    void allocation_stack_map() {
        out_ << "  call void (i64, i32, ...) @llvm.experimental.stackmap(i64 " << nextStackMap_++
             << ", i32 0, ptr " << (has_root_frame() ? "%gcroots" : "null") << ", i64 "
             << rootCount_ << ")\n";
    }

    void root_slot(std::string_view address, Id offset) {
        out_ << "  " << address << " = getelementptr ptr, ptr %gcroots, i64 " << offset << '\n';
        if (!resumable_) {
            out_ << "  store ptr null, ptr " << address << '\n';
        }
    }

    void push_root_frame() {
        if (resumable_ || !has_root_frame()) {
            return;
        }
        const auto result = temporary();
        out_ << "  " << result
             << " = call i32 @stalium_runtime_v1_gc_push_moving(ptr %runtime, ptr %gcroots, i64 "
             << rootCount_ << ")\n"
             << "  call void @st_require_success(i32 " << result << ")\n";
    }

    void pop_root_frame() {
        if (!resumable_ && has_root_frame()) {
            out_ << "  call void @stalium_runtime_v1_gc_pop(ptr %runtime)\n";
        }
    }

    void publish_root(Type type, std::string_view value, const mir::RootPath &path,
                      std::string_view address) {
        std::string field;
        if (!path.empty()) {
            // Inactive payload fields are initialized to zero, including nested references.
            field = temporary();
            out_ << "  " << field << " = extractvalue " << llvm_type(type) << ' ' << value;
            for (const auto index : path) {
                out_ << ", " << index;
            }
            out_ << '\n';
            value = field;
        }
        out_ << "  store ptr " << value << ", ptr " << address << '\n';
    }

    std::string reload_root(Type type, std::string value, const mir::RootPath &path,
                            const std::string &address) {
        const auto reference = temporary();
        out_ << "  " << reference << " = load ptr, ptr " << address << '\n';
        if (path.empty()) {
            return reference;
        }
        const auto rebuilt = temporary();
        out_ << "  " << rebuilt << " = insertvalue " << llvm_type(type) << ' ' << value << ", ptr "
             << reference;
        for (const auto index : path) {
            out_ << ", " << index;
        }
        out_ << '\n';
        return rebuilt;
    }

    // Operand evaluation may allocate. The root is authoritative after a safepoint.
    std::string reload_expression(Id id, std::string value) {
        if (const auto found = roots_.expressions.find(id); found != roots_.expressions.end()) {
            for (Id leaf = 0; leaf < found->second.size(); ++leaf) {
                value = reload_root(module_.expressions[id].type, std::move(value),
                                    found->second[leaf], gc_temporary(id, leaf));
            }
        }
        return value;
    }

    void publish_local_roots(Id local, Type type, std::string_view value) {
        if (const auto found = roots_.locals.find(local); found != roots_.locals.end()) {
            const auto &paths = found->second;
            for (Id leaf = 0; leaf < paths.size(); ++leaf) {
                if (!paths[leaf].empty()) {
                    publish_root(type, value, paths[leaf], local_root(local, leaf, paths[leaf]));
                }
            }
        }
    }

    void publish_temporary_root(Id expression, std::string_view value) {
        const auto &paths = roots_.expressions.at(expression);
        for (Id leaf = 0; leaf < paths.size(); ++leaf) {
            publish_root(module_.expressions[expression].type, value, paths[leaf],
                         gc_temporary(expression, leaf));
        }
        publishedRoots_.push_back(expression);
    }

    void clear_temporary_roots() {
        for (const auto expression : publishedRoots_) {
            for (Id leaf = 0; leaf < roots_.expressions.at(expression).size(); ++leaf) {
                out_ << "  store ptr null, ptr " << gc_temporary(expression, leaf) << '\n';
            }
        }
        publishedRoots_.clear();
    }

    bool is_await(Id expression) const {
        return module_.expressions[expression].kind == ExprKind::Await;
    }

    Id suspension_count(const mir::Function &function) const {
        Id count = 0;
        if (function.signature.asynchronous) {
            for (const auto &block : function.blocks) {
                for (const auto &instruction : block.instructions) {
                    count += static_cast<Id>(is_await(instruction.expression));
                }
                if (block.terminator->value) {
                    count += static_cast<Id>(is_await(*block.terminator->value));
                }
            }
        }
        return count;
    }

    bool has_local_storage(Id local) const {
        const auto found = roots_.locals.find(local);
        return found == roots_.locals.end() || !found->second.front().empty();
    }

    static std::string task_frame(Id id) {
        return "%st.frame" + std::to_string(id);
    }

    void resumable_task(Id id, const hir::Function &signature) {
        const auto frame = task_frame(id);
        const auto resultType = signature.result == Type::Unit || signature.result == Type::Never
                                    ? "i8"
                                    : llvm_type(signature.result);
        // Parameters start in the same frame slots used after suspension.
        out_ << frame << " = type { i64, ptr";
        for (Id index = 0; index < signature.locals.size(); ++index) {
            if (has_local_storage(index)) {
                out_ << ", " << llvm_type(signature.locals[index]);
            }
        }
        out_ << " }\ndefine internal ptr @st_task_create" << id << "(ptr %runtime";
        for (Id index = 0; index < signature.params.size(); ++index) {
            out_ << ", " << llvm_type(signature.params[index]) << " %arg" << index;
        }
        out_ << ") {\n  %task = call ptr @stalium_runtime_v1_task_create_relocatable(ptr %runtime, "
                "ptr "
                "@st_fn"
             << id << ", i64 ptrtoint (ptr getelementptr (" << frame
             << ", ptr null, i32 1) to i64), i64 " << rootCount_
             << ", i64 ptrtoint (ptr getelementptr (" << resultType
             << ", ptr null, i32 1) to i64), " << offset_arguments(signature.result) << ")\n";
        if (!signature.params.empty()) {
            out_ << "  %checked = call ptr @st_require_pointer(ptr %task)\n"
                    "  %frame = call ptr @stalium_runtime_v1_task_frame(ptr %checked)\n"
                    "  %gcroots = call ptr @stalium_runtime_v1_task_roots(ptr %checked)\n";
        }
        Id frameField = 2;
        Id root = 0;
        for (Id index = 0; index < signature.params.size(); ++index) {
            const auto type = signature.params[index];
            const auto arg = "%arg" + std::to_string(index);
            if (has_local_storage(index)) {
                const auto address = temporary();
                out_ << "  " << address << " = getelementptr " << frame
                     << ", ptr %frame, i32 0, i32 " << frameField++ << "\n  store "
                     << llvm_type(type) << ' ' << arg << ", ptr " << address << '\n';
            }
            if (const auto found = roots_.locals.find(index); found != roots_.locals.end()) {
                for (const auto &path : found->second) {
                    const auto address = temporary();
                    root_slot(address, root++);
                    publish_root(type, arg, path, address);
                }
            }
        }
        out_ << "  ret ptr %task\n}\n";
    }

    void resume_dispatch(Id count) {
        out_ << "  %state = load i64, ptr %suspend_state\n"
             << "  switch i64 %state, label %bad_resume [i64 0, label %start";
        for (Id index = 1; index <= count; ++index) {
            out_ << " i64 " << index << ", label %resume" << index;
        }
        out_ << "]\nbad_resume:\n"
             << "  call void @llvm.trap()\n"
             << "  unreachable\n";
        start_block("start");
    }

    std::string suspend_await(Id id) {
        const auto &expr = module_.expressions[id];
        const auto child = checked_pointer(expression(expr.operands.front()));
        const auto index = ++nextSuspension_;
        clear_temporary_roots();
        out_ << "  store ptr " << child << ", ptr %suspend_child\n"
             << "  store i64 " << index << ", ptr %suspend_state\n"
             << "  ret ptr " << child;
        debug_.location(out_, expr.span);
        out_ << '\n';
        start_block("resume" + std::to_string(index));
        const auto resumed = temporary();
        const auto cached = temporary();
        out_ << "  " << resumed << " = load ptr, ptr %suspend_child\n"
             << "  " << cached
             << " = call ptr @stalium_runtime_v1_task_typed_result(ptr %runtime, ptr " << resumed
             << ")\n";
        const auto address = checked_pointer(cached);
        if (expr.type == Type::Unit) {
            return {};
        }
        if (expr.type == Type::Never) {
            out_ << "  call void @llvm.trap()\n";
            return {};
        }
        const auto result = temporary();
        out_ << "  " << result << " = load " << llvm_type(expr.type) << ", ptr " << address << '\n';
        return result;
    }

    void foreign_declaration(const hir::Function &signature) {
        if (!foreignSymbols_.insert(signature.name).second) {
            return;
        }
        out_ << "declare " << llvm_type(signature.result) << " @" << signature.name << '(';
        for (Id index = 0; index < signature.params.size(); ++index) {
            out_ << (index == 0 ? "" : ", ") << llvm_type(signature.params[index]);
        }
        out_ << ")\n";
    }

    void function(Id id, const mir::Function &function) {
        const auto &signature = function.signature;
        currentResult_ = signature.result;
        nextTemp_ = 0;
        nextSuspension_ = 0;
        resumable_ = signature.asynchronous;
        roots_ = mir::managed_roots(module_, function);
        resultPaths_ =
            resumable_ ? mir::managed_paths(module_, signature.result) : mir::RootPaths{};
        rootCount_ = resultPaths_.size();
        for (const auto &[local, paths] : roots_.locals) {
            rootCount_ += paths.size();
        }
        for (const auto &[expression, paths] : roots_.expressions) {
            rootCount_ += paths.size();
        }
        if (resumable_) {
            resumable_task(id, signature);
            out_ << "\ndefine internal ptr @st_fn" << id
                 << "(ptr %runtime, ptr %frame, ptr %gcroots, ptr %task_result)";
        } else {
            out_ << "\ndefine internal " << llvm_type(signature.result) << " @st_fn" << id
                 << "(ptr %runtime";
            for (Id index = 0; index < signature.params.size(); ++index) {
                out_ << ", " << llvm_type(signature.params[index]) << " %arg" << index;
            }
            out_ << ')' << (signature.result == Type::Never ? " noreturn" : "");
        }
        debug_.begin_function(out_, id, signature);
        out_ << " {\nentry:\n";
        const auto frame = task_frame(id);
        if (resumable_) {
            out_ << "  %suspend_state = getelementptr " << frame << ", ptr %frame, i32 0, i32 0\n"
                 << "  %suspend_child = getelementptr " << frame << ", ptr %frame, i32 0, i32 1\n";
        } else if (has_root_frame()) {
            out_ << "  %gcroots = alloca ptr, i64 " << rootCount_ << '\n';
        }
        Id slot = 0;
        Id localField = 2;
        for (Id index = 0; index < signature.locals.size(); ++index) {
            const auto found = roots_.locals.find(index);
            if (has_local_storage(index)) {
                if (resumable_) {
                    out_ << "  %local" << index << " = getelementptr " << frame
                         << ", ptr %frame, i32 0, i32 " << localField++ << '\n';
                } else {
                    out_ << "  %local" << index << " = alloca "
                         << llvm_type(signature.locals[index]) << '\n';
                }
            }
            if (found != roots_.locals.end()) {
                for (Id leaf = 0; leaf < found->second.size(); ++leaf) {
                    root_slot(local_root(index, leaf, found->second[leaf]), slot++);
                }
            }
        }
        for (const auto &[expression, paths] : roots_.expressions) {
            for (Id leaf = 0; leaf < paths.size(); ++leaf) {
                root_slot(gc_temporary(expression, leaf), slot++);
            }
        }
        for (Id index = 0; index < resultPaths_.size(); ++index) {
            root_slot("%task_root" + std::to_string(index), slot++);
        }
        if (resumable_) {
            resume_dispatch(suspensions_[id]);
        } else {
            for (Id index = 0; index < signature.params.size(); ++index) {
                const auto arg = "%arg" + std::to_string(index);
                out_ << "  store " << llvm_type(signature.params[index]) << ' ' << arg
                     << ", ptr %local" << index << '\n';
                publish_local_roots(index, signature.params[index], arg);
            }
        }
        push_root_frame();
        out_ << "  br label %block0\n";
        for (Id index = 0; index < function.blocks.size(); ++index) {
            const auto &block = function.blocks[index];
            publishedRoots_.clear();
            start_block("block" + std::to_string(index));
            for (const auto &instruction : block.instructions) {
                const auto value = expression(instruction.expression);
                if (instruction.operation == mir::Operation::Store) {
                    out_ << "  store " << llvm_type(signature.locals[instruction.local]) << ' '
                         << value << ", ptr %local" << instruction.local;
                    debug_.location(out_, instruction.span);
                    out_ << '\n';
                    publish_local_roots(instruction.local, signature.locals[instruction.local],
                                        value);
                }
                clear_temporary_roots();
            }
            terminator(*block.terminator, signature.result);
        }
        out_ << "}\n";
    }

    void start_block(std::string label) {
        currentBlock_ = std::move(label);
        out_ << currentBlock_ << ":\n";
    }

    void terminator(const mir::Terminator &term, Type resultType) {
        switch (term.flow) {
        case mir::Flow::Unreachable:
            if (term.value) {
                (void)expression(*term.value);
            }
            out_ << "  unreachable";
            break;
        case mir::Flow::Jump:
            out_ << "  br label %block" << term.next;
            break;
        case mir::Flow::Branch: {
            const auto condition = expression(*term.value);
            clear_temporary_roots();
            out_ << "  br i1 " << condition << ", label %block" << term.next << ", label %block"
                 << term.alternative;
            break;
        }
        case mir::Flow::Return: {
            const auto value = term.value ? expression(*term.value) : std::string{};
            pop_root_frame();
            if (resumable_) {
                task_return(value);
            } else if (resultType == Type::Unit) {
                out_ << "  ret void";
            } else {
                out_ << "  ret " << llvm_type(resultType) << ' ' << value;
            }
            break;
        }
        }
        debug_.location(out_, term.span);
        out_ << '\n';
    }

    void task_return(std::string_view value) {
        if (currentResult_ != Type::Unit) {
            out_ << "  store " << llvm_type(currentResult_) << ' ' << value
                 << ", ptr %task_result\n";
            for (Id index = 0; index < resultPaths_.size(); ++index) {
                publish_root(currentResult_, value, resultPaths_[index],
                             "%task_root" + std::to_string(index));
            }
        }
        out_ << "  ret ptr null";
    }

    std::string temporary() {
        return "%v" + std::to_string(nextTemp_++);
    }

    std::string expression(Id id) {
        auto value = expression_impl(id);
        if (roots_.expressions.contains(id)) {
            publish_temporary_root(id, value);
        }
        return value;
    }

    std::string expression_impl(Id id) {
        const auto &expr = module_.expressions[id];
        switch (expr.kind) {
        case ExprKind::Integer:
        case ExprKind::Boolean:
        case ExprKind::Character:
            return std::to_string(expr.integer);
        case ExprKind::EnumCase:
            return enum_value(expr);
        case ExprKind::EnumTag:
        case ExprKind::EnumPayload:
            return enum_member(expr);
        case ExprKind::Float:
            return float_constant(expr.floating);
        case ExprKind::String:
            return "@.str" + std::to_string(id);
        case ExprKind::ArrayLiteral:
            return array_literal(id, expr);
        case ExprKind::Null:
            return "zeroinitializer";
        case ExprKind::Empty:
            return {};
        case ExprKind::UnwrapNullable:
        case ExprKind::LiftNullable:
        case ExprKind::UpcastReference:
        case ExprKind::ConvertFunction:
        case ExprKind::ConvertDistinct:
            return expression(expr.operands.front());
        case ExprKind::Coalesce:
            return coalesce(expr);
        case ExprKind::SafeMember:
            return safe_member(expr);
        case ExprKind::Field:
        case ExprKind::AssignField:
            return field(expr);
        case ExprKind::ConstructClass:
            return construct_class(expr);
        case ExprKind::InitializeClass:
            initialize_class(expr);
            return {};
        case ExprKind::MethodCall:
            return call(expr, id);
        case ExprKind::Conditional:
            return conditional(expr);
        case ExprKind::TypeTest: {
            const auto operand = expression(expr.operands.front());
            if (expr.text == "runtime-type") {
                const auto result = temporary();
                out_ << "  " << result << " = call i1 @st_is" << *hir::nominal_id(*expr.typeOperand)
                     << "(ptr " << operand << ")\n";
                return result;
            }
            if (expr.text == "present") {
                const auto type = module_.expressions[expr.operands.front()].type;
                const auto pointer = nullable_discriminator(type, operand);
                const auto result = temporary();
                out_ << "  " << result << " = icmp ne ptr " << pointer << ", null\n";
                return result;
            }
            return expr.integer == 0 ? "false" : "true";
        }
        case ExprKind::MakeNone:
            return "zeroinitializer";
        case ExprKind::MakeSome:
        case ExprKind::MakeOk:
        case ExprKind::MakeErr:
            return variant(expr);
        case ExprKind::VariantTag:
        case ExprKind::VariantValue:
        case ExprKind::VariantError:
            return variant_member(expr);
        case ExprKind::PropagateResult:
            return propagate_result(expr);
        case ExprKind::MapLiteral:
        case ExprKind::SetLiteral:
            return table_literal(id, expr);
        case ExprKind::MapLookup: {
            const auto found = map_lookup(expr);
            const auto address = checked_pointer(found);
            const auto result = temporary();
            out_ << "  " << result << " = load " << llvm_type(expr.type) << ", ptr " << address
                 << '\n';
            return result;
        }
        case ExprKind::Contains:
            return contains(expr);
        case ExprKind::CollectionLength:
        case ExprKind::ArrayLength: {
            const auto collection = expression(expr.operands.front());
            const auto type = module_.expressions[expr.operands.front()].type;
            return length(type, collection);
        }
        case ExprKind::Index: {
            auto base = expression(expr.operands[0]);
            const auto index = expression(expr.operands[1]);
            base = reload_expression(expr.operands[0], std::move(base));
            const auto address = array_address(expr.type, base, index);
            const auto result = temporary();
            out_ << "  " << result << " = load " << llvm_type(expr.type) << ", ptr " << address
                 << '\n';
            return result;
        }
        case ExprKind::AssignIndex:
            assign_index(expr);
            return {};
        case ExprKind::Load: {
            auto result = temporary();
            out_ << "  " << result << " = load " << llvm_type(expr.type) << ", ptr %local"
                 << expr.target << '\n';
            if (const auto found = roots_.locals.find(expr.target); found != roots_.locals.end()) {
                for (Id leaf = 0; leaf < found->second.size(); ++leaf) {
                    const auto &path = found->second[leaf];
                    if (!path.empty()) {
                        result = reload_root(expr.type, std::move(result), path,
                                             local_root(expr.target, leaf, path));
                    }
                }
            }
            return result;
        }
        case ExprKind::Unary: {
            const auto operand = expression(expr.operands.front());
            if (expr.text == "+") {
                return operand;
            }
            const auto result = temporary();
            out_ << "  " << result << " = ";
            if (expr.text == "!") {
                out_ << "xor i1 " << operand << ", true\n";
            } else if (expr.text == "~") {
                out_ << "xor " << llvm_type(expr.type) << ' ' << operand << ", -1\n";
            } else if (expr.type == Type::Float32 || expr.type == Type::Float64) {
                out_ << "fneg " << llvm_type(expr.type) << ' ' << operand << '\n';
            } else {
                out_ << "sub " << llvm_type(expr.type) << " 0, " << operand << '\n';
            }
            return result;
        }
        case ExprKind::Binary:
            return binary(expr);
        case ExprKind::Call:
        case ExprKind::ForeignCall:
            return call(expr);
        case ExprKind::Lambda:
        case ExprKind::FunctionReference:
            return make_callable(expr);
        case ExprKind::IndirectCall:
            return call(expr);
        case ExprKind::Concurrency:
            return concurrency(expr);
        case ExprKind::Await:
            return suspend_await(id);
        case ExprKind::Print:
            print(expr.operands.front());
            return {};
        }
        throw std::logic_error("invalid HIR expression");
    }

    std::string checked_pointer(const std::string &pointer) {
        const auto result = temporary();
        out_ << "  " << result << " = call ptr @st_require_pointer(ptr " << pointer << ")\n";
        return result;
    }

    std::string offset_arguments(Type type) const {
        const auto count = mir::managed_paths(module_, type).size();
        return "ptr " + (count == 0 ? "null" : collection_offsets(type)) + ", i64 " +
               std::to_string(count);
    }

    std::string save_stack() {
        const auto stack = temporary();
        out_ << "  " << stack << " = call ptr @llvm.stacksave.p0()\n";
        return stack;
    }

    std::string address_of(Id operand, const std::string &value) {
        const auto address = temporary();
        const auto layout = llvm_type(module_.expressions[operand].type);
        out_ << "  " << address << " = alloca " << layout << '\n'
             << "  store " << layout << ' ' << value << ", ptr " << address << '\n';
        return address;
    }

    void table_put(std::string_view table, Id keyId, const std::string &key,
                   std::optional<Id> valueId, const std::string &value) {
        const auto stack = save_stack();
        const auto keyAddress = address_of(keyId, key);
        const auto valueAddress = valueId ? address_of(*valueId, value) : "null";
        const auto inserted = temporary();
        out_ << "  " << inserted << " = call i32 @stalium_runtime_v1_table_put(ptr %runtime, ptr "
             << table << ", ptr " << keyAddress << ", ptr " << valueAddress << ")\n"
             << "  call void @llvm.stackrestore.p0(ptr " << stack << ")\n"
             << "  call void @st_require_success(i32 " << inserted << ")\n";
    }

    std::string table_literal(Id id, const hir::Expr &expr) {
        const bool map = expr.kind == ExprKind::MapLiteral;
        const auto keyType =
            collection_argument(expr.type, map ? StructuralKind::Map : StructuralKind::Set).value();
        const auto valueType = collection_argument(expr.type, StructuralKind::Map, 1);
        const auto created = temporary();
        allocation_stack_map();
        out_ << "  " << created << " = call ptr @stalium_runtime_v1_gc_table(ptr %runtime, i64 "
             << storage_size(keyType) << ", i64 " << (valueType ? storage_size(*valueType) : "0")
             << ", " << (valueType ? offset_arguments(*valueType) : "ptr null, i64 0") << ", ptr "
             << table_equality_symbol(keyType) << ")\n";
        auto result = checked_pointer(created);
        publish_temporary_root(id, result);
        for (Id index = 0; index < expr.operands.size(); ++index) {
            const auto keyId = expr.operands[index];
            auto key = expression(keyId);
            const auto valueId = map ? std::optional(expr.operands[++index]) : std::nullopt;
            const auto value = valueId ? expression(*valueId) : std::string{};
            key = reload_expression(keyId, std::move(key));
            result = reload_expression(id, std::move(result));
            table_put(result, keyId, key, valueId, value);
        }
        return result;
    }

    std::string map_lookup(const hir::Expr &expr) {
        auto collection = expression(expr.operands[0]);
        const auto key = expression(expr.operands[1]);
        collection = reload_expression(expr.operands[0], std::move(collection));
        const auto stack = save_stack();
        const auto keyAddress = address_of(expr.operands[1], key);
        const auto address = temporary();
        out_ << "  " << address << " = call ptr @stalium_runtime_v1_table_find(ptr " << collection
             << ", ptr " << keyAddress << ")\n"
             << "  call void @llvm.stackrestore.p0(ptr " << stack << ")\n";
        return address;
    }

    std::string contains(const hir::Expr &expr) {
        const auto address = map_lookup(expr);
        const auto result = temporary();
        out_ << "  " << result << " = icmp ne ptr " << address << ", null\n";
        return result;
    }

    std::string array_address(Type type, const std::string &array, const std::string &index,
                              bool checked = true) {
        if (checked) {
            out_ << "  call void @st_array_check(ptr " << array << ", i64 " << index << ")\n";
        }
        const auto address = temporary();
        out_ << "  " << address << " = getelementptr { i64, [0 x " << llvm_type(type) << "] }, ptr "
             << array << ", i32 0, i32 1, i64 " << index << '\n';
        return address;
    }

    void store_array_cell(Type type, const std::string &array, const std::string &address,
                          const std::string &value) {
        out_ << "  store " << llvm_type(type) << ' ' << value << ", ptr " << address << '\n';
        if (!mir::managed_paths(module_, type).empty()) {
            out_ << "  call void @stalium_runtime_v1_gc_write_barrier(ptr %runtime, ptr " << array
                 << ")\n";
        }
    }

    void assign_index(const hir::Expr &expr) {
        auto collection = expression(expr.operands[0]);
        auto key = expression(expr.operands[1]);
        const auto value = expression(expr.operands[2]);
        collection = reload_expression(expr.operands[0], std::move(collection));
        key = reload_expression(expr.operands[1], std::move(key));
        const auto collectionType = module_.expressions[expr.operands[0]].type;
        if (const auto element = collection_argument(collectionType, StructuralKind::Array)) {
            const auto address = array_address(*element, collection, key);
            store_array_cell(*element, collection, address, value);
        } else {
            table_put(collection, expr.operands[1], key, expr.operands[2], value);
        }
    }

    std::string array_literal(Id id, const hir::Expr &expr) {
        const auto element = collection_argument(expr.type, StructuralKind::Array).value();
        const auto raw = temporary();
        allocation_stack_map();
        out_ << "  " << raw << " = call ptr @stalium_runtime_v1_gc_array(ptr %runtime, i64 "
             << expr.operands.size() << ", i64 " << storage_size(element) << ", "
             << offset_arguments(element) << ")\n";
        auto result = checked_pointer(raw);
        publish_temporary_root(id, result);
        for (Id index = 0; index < expr.operands.size(); ++index) {
            const auto value = expression(expr.operands[index]);
            result = reload_expression(id, std::move(result));
            const auto address = array_address(element, result, std::to_string(index), false);
            store_array_cell(element, result, address, value);
        }
        return result;
    }

    void print(Id operand) {
        const auto value = expression(operand);
        const auto type = module_.expressions[operand].type;
        switch (type) {
        case Type::String:
            out_ << "  call void @st_print_string(ptr " << value << ")\n";
            break;
        case Type::Char:
            out_ << "  call void @st_print_char(i32 " << value << ")\n";
            break;
        case Type::Bool: {
            const auto selected = temporary();
            out_ << "  " << selected << " = select i1 " << value << ", ptr @.true, ptr @.false\n"
                 << "  call i32 @puts(ptr " << selected << ")\n";
            break;
        }
        case Type::Int:
        case Type::Int8:
        case Type::Int16:
        case Type::Int32:
        case Type::UInt8:
        case Type::UInt16:
        case Type::UInt32:
        case Type::UInt64: {
            const auto wide = widen_integer(type, value);
            out_ << "  call i32 (ptr, ...) @printf(ptr "
                 << (hir::is_unsigned_integer(type) ? "@.uintfmt" : "@.intfmt") << ", i64 " << wide
                 << ")\n";
            break;
        }
        case Type::Float32:
        case Type::Float64: {
            auto wide = value;
            if (type == Type::Float32) {
                wide = temporary();
                out_ << "  " << wide << " = fpext float " << value << " to double\n";
            }
            out_ << "  call i32 (ptr, ...) @printf(ptr @.floatfmt, double " << wide << ")\n";
            break;
        }
        case Type::Unit:
        case Type::Never:
        case Type::IntArray:
        case Type::NullableString:
        case Type::NullableIntArray:
        case Type::StringIntMap:
        case Type::StringSet:
        case Type::NullableStringIntMap:
        case Type::NullableStringSet:
        case Type::IntOption:
        case Type::IntStringResult:
        case Type::IntTask:
        case Type::TaskGroup:
        case Type::ScopedTask:
        case Type::NativeThread:
        case Type::Error:
            throw std::logic_error("cannot print this HIR value");
        }
    }

    std::string binary(const hir::Expr &expr) {
        auto left = expression(expr.operands[0]);
        if (expr.text == "&&" || expr.text == "||") {
            return short_circuit(expr, left);
        }
        const auto right = expression(expr.operands[1]);
        left = reload_expression(expr.operands[0], std::move(left));
        const auto type = hir::storage_type(module_.expressions[expr.operands.front()].type,
                                            module_.nominalTypes);
        if (expr.text == "==" || expr.text == "!=") {
            const auto equal = equal_value(type, left, right);
            if (expr.text == "!=") {
                const auto inverted = temporary();
                out_ << "  " << inverted << " = xor i1 " << equal << ", true\n";
                return inverted;
            }
            return equal;
        }
        const auto result = temporary();
        if (type == Type::Float32 || type == Type::Float64) {
            out_ << "  " << result << " = " << float_instruction(expr.text) << ' '
                 << llvm_type(type) << ' ' << left << ", " << right << '\n';
        } else if (expr.text == "<<" || expr.text == ">>" || expr.text == "**" ||
                   expr.text == "/" || expr.text == "%") {
            return checked_integer_binary(type, expr.text, left, right);
        } else {
            out_ << "  " << result << " = "
                 << binary_instruction(expr.text, hir::is_unsigned_integer(type)) << ' '
                 << llvm_type(type) << ' ' << left << ", " << right << '\n';
        }
        return result;
    }

    std::string widen_integer(Type type, const std::string &value) {
        if (hir::integer_width(type) == 64) {
            return value;
        }
        const auto wide = temporary();
        out_ << "  " << wide << " = " << (hir::is_unsigned_integer(type) ? "zext" : "sext") << ' '
             << llvm_type(type) << ' ' << value << " to i64\n";
        return wide;
    }

    std::string checked_integer_binary(Type type, std::string_view op, const std::string &left,
                                       const std::string &right) {
        const auto wideLeft = widen_integer(type, left);
        const auto wideRight = widen_integer(type, right);
        const bool isUnsigned = hir::is_unsigned_integer(type);
        const auto width = hir::integer_width(type);
        const auto wideResult = temporary();
        const bool shift = op == "<<" || op == ">>";
        std::string_view instruction;
        if (shift) {
            instruction = op == "<<" ? "shl" : isUnsigned ? "lshr" : "ashr";
        } else if (op == "**") {
            instruction = "pow";
        } else if (op == "/") {
            instruction = isUnsigned ? "udiv" : "sdiv";
        } else {
            instruction = isUnsigned ? "urem" : "srem";
        }
        out_ << "  " << wideResult << " = call i64 @st_" << instruction << "(i64 " << wideLeft
             << ", i64 " << wideRight;
        if (shift) {
            out_ << ", i64 " << width;
        } else if (op == "**") {
            out_ << ", i1 " << (isUnsigned ? "false" : "true");
        }
        out_ << ")\n";
        if (width == 64) {
            return wideResult;
        }
        const auto result = temporary();
        out_ << "  " << result << " = trunc i64 " << wideResult << " to " << llvm_type(type)
             << '\n';
        return result;
    }

    std::string variant(const hir::Expr &expr) {
        const auto operand = expression(expr.operands.front());
        return make_variant(expr.type, operand, expr.kind == ExprKind::MakeErr);
    }

    std::string insert_field(Type type, std::string_view aggregate, Type fieldType,
                             std::string_view value, Id index) {
        const auto result = temporary();
        out_ << "  " << result << " = insertvalue " << llvm_type(type) << ' ' << aggregate << ", "
             << llvm_type(fieldType) << ' ' << value << ", " << index << '\n';
        return result;
    }

    std::string extract_field(Type type, std::string_view aggregate, Id index) {
        const auto result = temporary();
        out_ << "  " << result << " = extractvalue " << llvm_type(type) << ' ' << aggregate << ", "
             << index << '\n';
        return result;
    }

    Id enum_field(Type type, std::int64_t tag) const {
        Id first = 1;
        for (const auto &item : hir::enum_cases(type, module_.types, module_.nominalTypes)) {
            if (item.tag == tag) {
                return first;
            }
            first += item.payload.size();
        }
        throw std::logic_error("invalid enum case");
    }

    std::string enum_value(const hir::Expr &expr) {
        const auto tag = std::to_string(expr.integer);
        if (hir::storage_type(expr.type, module_.nominalTypes) == Type::Int) {
            return tag;
        }
        auto value = insert_field(expr.type, "zeroinitializer", Type::Int, tag, 0);
        auto field = enum_field(expr.type, expr.integer);
        std::vector<std::string> operands;
        for (const auto id : expr.operands) {
            operands.push_back(expression(id));
        }
        for (Id index = 0; index < operands.size(); ++index) {
            const auto id = expr.operands[index];
            const auto operand = reload_expression(id, std::move(operands[index]));
            value = insert_field(expr.type, value, module_.expressions[id].type, operand, field++);
        }
        return value;
    }

    std::string enum_member(const hir::Expr &expr) {
        const auto id = expr.operands.front();
        const auto type = module_.expressions[id].type;
        const auto value = expression(id);
        const auto tag = extract_field(type, value, 0);
        if (expr.kind == ExprKind::EnumTag) {
            return tag;
        }
        const auto selected = temporary();
        out_ << "  " << selected << " = icmp eq i64 " << tag << ", " << expr.integer << '\n';
        require_tag(selected);
        return extract_field(type, value, enum_field(type, expr.integer) + expr.target);
    }

    void require_tag(std::string_view valid) {
        const auto status = temporary();
        out_ << "  " << status << " = zext i1 " << valid << " to i32\n"
             << "  call void @st_require_success(i32 " << status << ")\n";
    }

    std::string make_variant(Type variantType, const std::string &operand, bool error) {
        if (error) {
            const auto payload = hir::result_error(variantType, module_.types).value();
            return insert_field(variantType, "zeroinitializer", payload, operand, 2);
        }
        auto payload = hir::option_payload(variantType, module_.types);
        if (!payload) {
            payload = hir::result_value(variantType, module_.types);
        }
        const auto value =
            insert_field(variantType, "zeroinitializer", payload.value(), operand, 1);
        return insert_field(variantType, value, Type::Bool, "true", 0);
    }

    std::string length(Type type, const std::string &collection) {
        const auto result = temporary();
        if (collection_argument(type, StructuralKind::Array)) {
            out_ << "  " << result << " = load i64, ptr " << collection << '\n';
        } else {
            out_ << "  " << result << " = call i64 @stalium_runtime_v1_table_length(ptr "
                 << collection << ")\n";
        }
        return result;
    }

    std::string safe_member(const hir::Expr &expr) {
        const auto base = expr.operands.front();
        const auto receiver = expression(base);
        const auto absentBlock = currentBlock_;
        const auto present = temporary();
        const auto suffix = std::to_string(nextTemp_++);
        const auto memberBlock = "safe_member" + suffix;
        const auto endBlock = "safe_end" + suffix;
        out_ << "  " << present << " = icmp ne ptr " << receiver << ", null\n"
             << "  br i1 " << present << ", label %" << memberBlock << ", label %" << endBlock
             << '\n';
        start_block(memberBlock);
        const auto payload = hir::native_nullable_payload(module_.expressions[base].type,
                                                          module_.types, module_.nominalTypes)
                                 .value();
        const auto member = hir::is_native_class(payload, module_.nominalTypes)
                                ? load_field(*hir::nominal_id(payload), expr.target, receiver)
                                : length(payload, receiver);
        const auto value = hir::option_payload(expr.type, module_.types)
                               ? make_variant(expr.type, member, false)
                               : member;
        out_ << "  br label %" << endBlock << '\n';
        start_block(endBlock);
        const auto result = temporary();
        out_ << "  " << result << " = phi " << llvm_type(expr.type) << " [zeroinitializer, %"
             << absentBlock << "], [" << value << ", %" << memberBlock << "]\n";
        return result;
    }

    std::string variant_member(const hir::Expr &expr) {
        const auto base = expr.operands.front();
        const auto value = expression(base);
        const auto type = module_.expressions[base].type;
        const auto tag = extract_field(type, value, 0);
        if (expr.kind == ExprKind::VariantTag) {
            return tag;
        }
        auto valid = tag;
        const bool error = expr.kind == ExprKind::VariantError;
        if (error) {
            valid = temporary();
            out_ << "  " << valid << " = xor i1 " << tag << ", true\n";
        }
        require_tag(valid);
        return extract_field(type, value, error ? 2 : 1);
    }

    std::string propagate_result(const hir::Expr &expr) {
        const auto base = expr.operands.front();
        const auto type = module_.expressions[base].type;
        const auto value = expression(base);
        const auto tag = extract_field(type, value, 0);
        const auto suffix = std::to_string(nextTemp_++);
        const auto success = "result_success" + suffix;
        const auto failure = "result_failure" + suffix;
        out_ << "  br i1 " << tag << ", label %" << success << ", label %" << failure << '\n';
        start_block(failure);
        const auto error = extract_field(type, value, 2);
        const auto propagated = make_variant(currentResult_, error, true);
        pop_root_frame();
        if (resumable_) {
            task_return(propagated);
            out_ << '\n';
        } else {
            out_ << "  ret " << llvm_type(currentResult_) << ' ' << propagated << '\n';
        }
        start_block(success);
        return extract_field(type, value, 1);
    }

    std::string nullable_discriminator(Type type, const std::string &value) {
        if (llvm_type(type) == "{ ptr, ptr }") {
            return extract_field(type, value, 0);
        }
        return value;
    }

    std::string coalesce(const hir::Expr &expr) {
        const auto left = expression(expr.operands[0]);
        const auto pointer =
            nullable_discriminator(module_.expressions[expr.operands[0]].type, left);
        const auto leftBlock = currentBlock_;
        const auto missing = temporary();
        const auto suffix = std::to_string(nextTemp_++);
        const auto fallbackBlock = "fallback" + suffix;
        const auto endBlock = "coalesce" + suffix;
        out_ << "  " << missing << " = icmp eq ptr " << pointer << ", null\n"
             << "  br i1 " << missing << ", label %" << fallbackBlock << ", label %" << endBlock
             << '\n';
        start_block(fallbackBlock);
        const auto fallback = expression(expr.operands[1]);
        const auto fallbackExit = currentBlock_;
        out_ << "  br label %" << endBlock << '\n';
        start_block(endBlock);
        const auto result = temporary();
        out_ << "  " << result << " = phi " << llvm_type(expr.type) << " [" << left << ", %"
             << leftBlock << "], [" << fallback << ", %" << fallbackExit << "]\n";
        return result;
    }

    std::string short_circuit(const hir::Expr &expr, const std::string &left) {
        const bool conjunction = expr.text == "&&";
        const auto labelSuffix = std::to_string(nextTemp_++);
        const auto rightBlock = "logic_right" + labelSuffix;
        const auto endBlock = "logic_end" + labelSuffix;
        const auto leftBlock = currentBlock_;
        out_ << "  br i1 " << left << ", label %" << (conjunction ? rightBlock : endBlock)
             << ", label %" << (conjunction ? endBlock : rightBlock) << '\n';
        start_block(rightBlock);
        const auto right = expression(expr.operands[1]);
        const auto rightExit = currentBlock_;
        out_ << "  br label %" << endBlock << '\n';
        start_block(endBlock);
        const auto result = temporary();
        out_ << "  " << result << " = phi i1 [" << (conjunction ? "false" : "true") << ", %"
             << leftBlock << "], [" << right << ", %" << rightExit << "]\n";
        return result;
    }

    std::string conditional(const hir::Expr &expr) {
        const auto condition = expression(expr.operands[0]);
        const auto suffix = std::to_string(nextTemp_++);
        const auto trueBlock = "conditional_true" + suffix;
        const auto falseBlock = "conditional_false" + suffix;
        const auto endBlock = "conditional_end" + suffix;
        out_ << "  br i1 " << condition << ", label %" << trueBlock << ", label %" << falseBlock
             << '\n';
        start_block(trueBlock);
        const auto whenTrue = expression(expr.operands[1]);
        const auto trueExit = currentBlock_;
        const bool trueReturns = module_.expressions[expr.operands[1]].type != Type::Never;
        if (trueReturns) {
            out_ << "  br label %" << endBlock << '\n';
        } else {
            out_ << "  unreachable\n";
        }
        start_block(falseBlock);
        const auto whenFalse = expression(expr.operands[2]);
        const auto falseExit = currentBlock_;
        const bool falseReturns = module_.expressions[expr.operands[2]].type != Type::Never;
        if (falseReturns) {
            out_ << "  br label %" << endBlock << '\n';
        } else {
            out_ << "  unreachable\n";
        }
        start_block(endBlock);
        if (expr.type == Type::Unit || expr.type == Type::Never) {
            return {};
        }
        if (!trueReturns || !falseReturns) {
            return trueReturns ? whenTrue : whenFalse;
        }
        const auto result = temporary();
        out_ << "  " << result << " = phi " << llvm_type(expr.type) << " [" << whenTrue << ", %"
             << trueExit << "], [" << whenFalse << ", %" << falseExit << "]\n";
        return result;
    }

    std::string concurrency(const hir::Expr &expr) {
        using hir::ConcurrencyOp;
        const auto operation = static_cast<ConcurrencyOp>(expr.target);
        const auto &signature = *hir::concurrency_signature(expr.target);
        std::vector<std::string> values;
        for (const auto operand : expr.operands) {
            values.push_back(expression(operand));
        }
        const auto emit = [&](std::string_view type, std::string_view symbol, std::string args) {
            const auto result = temporary();
            out_ << "  " << result << " = call " << type << " @stalium_runtime_v1_" << symbol
                 << "(ptr %runtime" << args << ")\n";
            return result;
        };
        std::string code;
        std::string environment;
        if (signature.callback) {
            const auto index = *signature.callback;
            const auto type = module_.expressions[expr.operands[index]].type;
            code = extract_field(type, values[index], 0);
            environment = extract_field(type, values[index], 1);
            if (operation != ConcurrencyOp::WithGroup) {
                const auto empty = temporary();
                const auto status = temporary();
                out_ << "  " << empty << " = icmp eq ptr " << environment << ", null\n"
                     << "  " << status << " = zext i1 " << empty << " to i32\n"
                     << "  call void @st_require_success(i32 " << status << ")\n";
            }
        }
        switch (operation) {
        case ConcurrencyOp::WithGroup: {
            const auto stack = save_stack();
            const auto slot = temporary();
            out_ << "  " << slot << " = alloca i64\n";
            allocation_stack_map();
            const auto status = emit("i32", "with_task_group",
                                     ", ptr " + code + ", ptr " + environment + ", ptr " + slot);
            const auto result = temporary();
            out_ << "  call void @st_require_success(i32 " << status << ")\n"
                 << "  " << result << " = load i64, ptr " << slot << '\n'
                 << "  call void @llvm.stackrestore.p0(ptr " << stack << ")\n";
            return result;
        }
        case ConcurrencyOp::Spawn:
            return checked_pointer(
                emit("ptr", "group_spawn",
                     ", ptr " + values[0] + ", ptr " + code + ", i64 " + values[2]));
        case ConcurrencyOp::StartThread:
            return checked_pointer(
                emit("ptr", "thread_start", ", ptr " + code + ", i64 " + values[1]));
        case ConcurrencyOp::ReadByte:
            return checked_pointer(
                emit("ptr", "async_read_byte", ", ptr " + values[0] + ", i64 " + values[1]));
        case ConcurrencyOp::Sleep:
            return checked_pointer(emit("ptr", "async_sleep", ", i64 " + values[0]));
        case ConcurrencyOp::BlockOn: {
            allocation_stack_map();
            const auto address =
                checked_pointer(emit("ptr", "task_await_typed", ", ptr " + values[0]));
            const auto result = temporary();
            out_ << "  " << result << " = load i64, ptr " << address << '\n';
            return result;
        }
        case ConcurrencyOp::Join:
        case ConcurrencyOp::JoinThread: {
            const auto found =
                operation == ConcurrencyOp::Join
                    ? emit("ptr", "group_join", ", ptr " + values[0] + ", ptr " + values[1])
                    : emit("ptr", "thread_join", ", ptr " + values[0]);
            const auto fallback = temporary();
            const auto present = temporary();
            const auto address = temporary();
            const auto value = temporary();
            const auto tagged = temporary();
            const auto result = temporary();
            const auto stack = save_stack();
            out_ << "  " << fallback << " = alloca i64\n"
                 << "  store i64 0, ptr " << fallback << '\n'
                 << "  " << present << " = icmp ne ptr " << found << ", null\n"
                 << "  " << address << " = select i1 " << present << ", ptr " << found << ", ptr "
                 << fallback << '\n'
                 << "  " << value << " = load i64, ptr " << address << '\n'
                 << "  call void @llvm.stackrestore.p0(ptr " << stack << ")\n"
                 << "  " << tagged << " = insertvalue %st.option zeroinitializer, i1 " << present
                 << ", 0\n"
                 << "  " << result << " = insertvalue %st.option " << tagged << ", i64 " << value
                 << ", 1\n";
            return result;
        }
        case ConcurrencyOp::Cancel:
        case ConcurrencyOp::IsCancelled: {
            const auto status = operation == ConcurrencyOp::Cancel
                                    ? emit("i32", "group_cancel", ", ptr " + values[0])
                                    : emit("i32", "is_cancelled", "");
            const auto result = temporary();
            out_ << "  " << result << " = icmp ne i32 " << status << ", 0\n";
            return result;
        }
        }
        throw std::logic_error("invalid concurrency operation");
    }

    std::string create_task(Id target, const std::vector<std::string> &arguments) {
        const auto allocated = temporary();
        const auto &params = module_.functions[target].signature.params;
        out_ << "  " << allocated << " = call ptr @st_task_create" << target << "(ptr %runtime";
        for (Id index = 0; index < arguments.size(); ++index) {
            out_ << ", " << llvm_type(params[index]) << ' ' << arguments[index];
        }
        out_ << ")\n";
        return checked_pointer(allocated);
    }

    static std::string capture_layout(Id target) {
        return "%st.captures." + std::to_string(target);
    }

    void emit_callable(const hir::Expr &expr) {
        const auto target = std::to_string(expr.target);
        const auto &function = module_.functions[expr.target].signature;
        const auto arity = function.params.size() - expr.operands.size();
        const auto layout = capture_layout(expr.target);
        std::vector<mir::RootPath> references;
        if (!expr.operands.empty()) {
            out_ << layout << " = type { ";
            for (Id index = arity; index < function.params.size(); ++index) {
                const auto type = function.params[index];
                out_ << (index == arity ? "" : ", ") << llvm_type(type);
                for (const auto &suffix : mir::managed_paths(module_, type)) {
                    mir::RootPath path{index - arity};
                    path.insert(path.end(), suffix.begin(), suffix.end());
                    references.push_back(std::move(path));
                }
            }
            out_ << " }\n@.captures" << target << " = private constant [" << references.size()
                 << " x i64] [";
            for (Id index = 0; index < references.size(); ++index) {
                out_ << (index == 0 ? "" : ", ") << "i64 ptrtoint (ptr getelementptr (" << layout
                     << ", ptr null, i32 0";
                for (const auto field : references[index]) {
                    out_ << ", i32 " << field;
                }
                out_ << ") to i64)";
            }
            out_ << "]\n";
        }
        const auto output = function.asynchronous ? "ptr" : llvm_type(function.result);
        out_ << "define internal " << output << " @st_callable" << target
             << "(ptr %runtime, ptr %environment";
        for (Id index = 0; index < arity; ++index) {
            out_ << ", " << llvm_type(function.params[index]) << " %value" << index;
        }
        out_ << ") {\nentry:\n";
        for (Id index = arity; index < function.params.size(); ++index) {
            out_ << "  %address" << index << " = getelementptr inbounds " << layout
                 << ", ptr %environment, i32 0, i32 " << index - arity << '\n'
                 << "  %value" << index << " = load " << llvm_type(function.params[index])
                 << ", ptr %address" << index << '\n';
        }
        const bool returnsValue = output != "void";
        out_ << (returnsValue ? "  %result = " : "  ") << "call " << output << ' '
             << (function.asynchronous ? "@st_task_create" : "@st_fn") << target << "(ptr %runtime";
        for (Id index = 0; index < function.params.size(); ++index) {
            out_ << ", " << llvm_type(function.params[index]) << " %value" << index;
        }
        out_ << ")\n  ret " << output << (returnsValue ? " %result" : "") << "\n}\n";
    }

    std::string make_callable(const hir::Expr &expr) {
        const auto target = std::to_string(expr.target);
        const auto code = "@st_callable" + target;
        if (expr.operands.empty()) {
            return "{ ptr " + code + ", ptr null }";
        }
        std::vector<std::string> captures;
        Id roots = 0;
        for (const auto operand : expr.operands) {
            captures.push_back(expression(operand));
            roots += mir::managed_paths(module_, module_.expressions[operand].type).size();
        }
        const auto layout = capture_layout(expr.target);
        const auto raw = temporary();
        allocation_stack_map();
        out_ << "  " << raw << " = call ptr @stalium_runtime_v1_gc_object(ptr %runtime, "
             << "i64 ptrtoint (ptr getelementptr (" << layout << ", ptr null, i32 1) to i64), ptr "
             << (roots == 0 ? "null" : "@.captures" + target) << ", i64 " << roots << ")\n";
        const auto environment = checked_pointer(raw);
        for (Id index = 0; index < captures.size(); ++index) {
            const auto value = reload_expression(expr.operands[index], std::move(captures[index]));
            const auto address = temporary();
            out_ << "  " << address << " = getelementptr inbounds " << layout << ", ptr "
                 << environment << ", i32 0, i32 " << index << '\n';
            out_ << "  store " << llvm_type(module_.expressions[expr.operands[index]].type) << ' '
                 << value << ", ptr " << address << '\n';
        }
        const auto result = temporary();
        out_ << "  " << result << " = insertvalue { ptr, ptr } { ptr " << code
             << ", ptr null }, ptr " << environment << ", 1\n";
        return result;
    }

    std::string call(const hir::Expr &expr, std::optional<Id> dispatch = std::nullopt) {
        std::vector<std::string> values;
        for (const auto id : expr.operands) {
            values.push_back(expression(id));
        }
        for (Id index = 0; index < values.size(); ++index) {
            values[index] = reload_expression(expr.operands[index], std::move(values[index]));
        }
        std::optional<std::string> derivedClass;
        if (expr.text == "initialize-base") {
            const auto base = hir::nominal_id(module_.expressions[expr.operands.front()].type);
            derivedClass = temporary();
            out_ << "  " << *derivedClass << " = load i64, ptr " << values.front() << '\n'
                 << "  store i64 " << *base << ", ptr " << values.front() << '\n';
        }
        const bool indirect = expr.kind == ExprKind::IndirectCall;
        if (!dispatch && !indirect && module_.functions[expr.target].signature.asynchronous) {
            return create_task(expr.target, values);
        }
        const bool foreign = expr.kind == ExprKind::ForeignCall;
        const auto callableType =
            indirect ? module_.expressions[expr.operands.front()].type : Type::Error;
        const auto callee = dispatch   ? "@st_dispatch" + std::to_string(*dispatch)
                            : indirect ? extract_field(callableType, values.front(), 0)
                            : foreign  ? "@" + module_.functions[expr.target].signature.name
                                       : "@st_fn" + std::to_string(expr.target);
        const auto environment =
            indirect ? extract_field(callableType, values.front(), 1) : std::string{};
        std::string result;
        out_ << "  ";
        if (expr.type != Type::Unit && expr.type != Type::Never) {
            result = temporary();
            out_ << result << " = ";
        }
        out_ << "call " << llvm_type(expr.type) << ' ' << callee << '(';
        if (!foreign) {
            out_ << "ptr %runtime";
        }
        if (indirect) {
            out_ << ", ptr " << environment;
        }
        for (Id index = indirect ? 1 : 0; index < values.size(); ++index) {
            out_ << (foreign && index == 0 ? "" : ", ")
                 << llvm_type(module_.expressions[expr.operands[index]].type) << ' '
                 << values[index];
        }
        out_ << ')';
        debug_.location(out_, expr.span);
        out_ << '\n';
        if (derivedClass) {
            const auto receiver =
                reload_expression(expr.operands.front(), std::move(values.front()));
            out_ << "  store i64 " << *derivedClass << ", ptr " << receiver << '\n';
        }
        return result;
    }

    std::ostream &out_;
    const mir::Module &module_;
    DebugInfo debug_;
    Type currentResult_{};
    std::set<Type> emittedLayouts_;
    std::set<std::string> foreignSymbols_{"putchar"};
    Id nextTemp_{};
    Id nextSuspension_{};
    bool resumable_{};
    std::vector<Id> suspensions_;
    std::uint64_t nextStackMap_{};
    mir::ManagedRoots roots_;
    mir::RootPaths resultPaths_;
    Id rootCount_{};
    std::vector<Id> publishedRoots_;
    std::string currentBlock_;
};

} // namespace

void emit_llvm(std::ostream &out, const mir::Module &module, hir::Id entry, Sources sources) {
    Emitter(out, module, sources).emit(entry);
}

} // namespace stalium::codegen
