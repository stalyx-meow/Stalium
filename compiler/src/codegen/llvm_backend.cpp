#include "stalium/codegen/llvm_backend.hpp"

#include <llvm/AsmParser/Parser.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/CodeGen.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

#include <memory>
#include <system_error>

namespace stalium::codegen {

bool emit_native_object(std::string_view ir, const std::filesystem::path &output,
                        std::string &error) {
    static const bool initialized =
        !llvm::InitializeNativeTarget() && !llvm::InitializeNativeTargetAsmPrinter();
    if (!initialized) {
        error = "LLVM SDK does not support native object emission on this host";
        return false;
    }

    llvm::LLVMContext context;
    llvm::SMDiagnostic diagnostic;
    auto module =
        llvm::parseAssemblyString(llvm::StringRef(ir.data(), ir.size()), diagnostic, context);
    if (!module) {
        llvm::raw_string_ostream details(error);
        diagnostic.print("staliumc", details);
        return false;
    }

    const llvm::Triple triple(llvm::sys::getProcessTriple());
    const auto *target = llvm::TargetRegistry::lookupTarget(triple, error);
    if (target == nullptr) {
        return false;
    }
    const std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(
        triple, "generic", "", llvm::TargetOptions{}, llvm::Reloc::PIC_));
    if (!machine) {
        error = "LLVM could not create a target machine for " + triple.str();
        return false;
    }
    module->setTargetTriple(triple);
    module->setDataLayout(machine->createDataLayout());

    llvm::raw_string_ostream details(error);
    if (llvm::verifyModule(*module, &details)) {
        return false;
    }

    std::error_code status;
    llvm::raw_fd_ostream object(output.string(), status, llvm::sys::fs::OF_None);
    if (status) {
        error = "cannot write LLVM object: " + status.message();
        return false;
    }
    llvm::legacy::PassManager passes;
    if (machine->addPassesToEmitFile(passes, object, nullptr, llvm::CodeGenFileType::ObjectFile)) {
        error = "LLVM does not support emitting an object for " + triple.str();
        return false;
    }
    passes.run(*module);
    object.close();
    if (object.has_error()) {
        error = "LLVM object write failed: " + object.error().message();
        object.clear_error();
        return false;
    }
    return true;
}

} // namespace stalium::codegen
