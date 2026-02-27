/**
 * @file p2_optimizer.cpp
 * @brief LLVM Bitcode Optimizer
 * 
 * Main entry point for the LLVM bitcode optimizer. Handles:
 * - Command line argument processing
 * - Bitcode file I/O operations
 * - Common Subexpression Elimination (CSE)
 * - Dead code elimination
 * - Instruction simplification
 * - Statistics collection
 * 
 * This optimizer focuses on eliminating redundancy at multiple levels:
 * 1. Expression-level redundancy (CSE)
 * 2. Memory-level redundancy (redundant loads/stores)
 * 3. Instruction-level simplification
 * 4. Dead code elimination
 * 
 * @author Dev Desai & Misha Joshi
 * @date 4/16/2025
 */

//-----------------------------------------------------------------------------
// System Includes
//-----------------------------------------------------------------------------
#include <fstream>
#include <memory>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

//-----------------------------------------------------------------------------
// LLVM Includes
//-----------------------------------------------------------------------------
#include "llvm-c/Core.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Bitcode/BitcodeWriter.h"
#include "llvm/Bitcode/BitcodeReader.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/IRReader/IRReader.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/LinkAllPasses.h"
#include "llvm/Support/ManagedStatic.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Analysis/InstructionSimplify.h"
#include "llvm/IR/Dominators.h"        // Required for dominator tree analysis

using namespace llvm;

//-----------------------------------------------------------------------------
// Forward Declarations
//-----------------------------------------------------------------------------
static void CommonSubexpressionElimination(Module *M);
static void summarize(Module *M);
static void print_csv_file(std::string outputfile);

//-----------------------------------------------------------------------------
// Command Line Options
//-----------------------------------------------------------------------------
// These options control the optimizer's behavior from the command line

static cl::opt<std::string>
        InputFilename(cl::Positional, cl::desc("<input bitcode>"), cl::Required, cl::init("-"));

static cl::opt<std::string>
        OutputFilename(cl::Positional, cl::desc("<output bitcode>"), cl::Required, cl::init("out.bc"));

static cl::opt<bool>
        Mem2Reg("mem2reg",
                cl::desc("Perform memory to register promotion before CSE."),
                cl::init(false));

static cl::opt<bool>
        NoCSE("no-cse",
              cl::desc("Do not perform CSE Optimization."),
              cl::init(false));

static cl::opt<bool>
        Verbose("verbose",
                cl::desc("Verbose stats."),
                cl::init(false));

static cl::opt<bool>
        NoCheck("no",
                cl::desc("Do not check for valid IR."),
                cl::init(false));

//-----------------------------------------------------------------------------
// Statistics Counters
//-----------------------------------------------------------------------------
// These statistic counters track the effectiveness of each optimization type
// Each counter represents a specific type of redundancy eliminated by the optimizer

static llvm::Statistic nFunctions = {"", "Functions", "number of functions"};
static llvm::Statistic nInstructions = {"", "Instructions", "number of instructions"};
static llvm::Statistic nLoads = {"", "Loads", "number of loads"};
static llvm::Statistic nStores = {"", "Stores", "number of stores"};
static llvm::Statistic CSEDead = {"", "CSEDead", "CSE found dead instructions"};            // Tracks eliminated dead code
static llvm::Statistic CSEElim = {"", "CSEElim", "CSE redundant instructions"};             // Tracks eliminated redundant instructions
static llvm::Statistic CSESimplify = {"", "CSESimplify", "CSE simplified instructions"};    // Tracks simplified instructions
static llvm::Statistic CSELdElim = {"", "CSELdElim", "CSE redundant loads"};                // Tracks eliminated redundant loads
static llvm::Statistic CSEStore2Load = {"", "CSEStore2Load", "CSE forwarded store to load"}; // Tracks store-to-load forwarding operations
static llvm::Statistic CSEStElim = {"", "CSEStElim", "CSE redundant stores"};               // Tracks eliminated redundant stores

//-----------------------------------------------------------------------------
// Main Program
//-----------------------------------------------------------------------------

/**
 * @brief Main optimizer entry point
 * @param argc Argument count
 * @param argv Argument vector
 * @return 0 on success, 1 on failure
 * 
 * Handles:
 * - Command line argument processing
 * - Input/output file setup
 * - Optimization pipeline execution
 * - Statistics collection and reporting
 * 
 * The main function orchestrates the entire optimization process:
 * 1. Parse command line options
 * 2. Setup file I/O handlers
 * 3. Parse the input bitcode file
 * 4. Run mem2reg if requested
 * 5. Run the CSE optimization passes
 * 6. Collect and report statistics
 * 7. Verify the resulting IR if requested
 * 8. Write the optimized bitcode to output file
 */
int main(int argc, char **argv) {
    //---------------------------------------------------------------------
    // Initialization
    //---------------------------------------------------------------------
    cl::ParseCommandLineOptions(argc, argv, "llvm system compiler\n");
    llvm_shutdown_obj Y;  // Call llvm_shutdown() on exit - ensures proper cleanup
    LLVMContext Context;
    EnableStatistics();   // Enables the statistics collection infrastructure

    //---------------------------------------------------------------------
    // Output File Setup
    //---------------------------------------------------------------------
    std::unique_ptr<ToolOutputFile> Out;
    std::string ErrorInfo;
    std::error_code EC;
    Out.reset(new ToolOutputFile(OutputFilename.c_str(), EC, sys::fs::OF_None));

    //---------------------------------------------------------------------
    // Input Module Parsing
    //---------------------------------------------------------------------
    // Parse the input LLVM bitcode file into an in-memory Module object
    SMDiagnostic Err;
    std::unique_ptr<Module> M = parseIRFile(InputFilename, Err, Context);

    if (M.get() == 0) {
        Err.print(argv[0], errs());
        return 1;
    }

    //---------------------------------------------------------------------
    // Optimization Pipeline
    //---------------------------------------------------------------------
    // If mem2reg is enabled, promote memory to registers first
    // This often exposes more opportunities for CSE and other optimizations
    if (Mem2Reg) {
        legacy::PassManager Passes;
        Passes.add(createPromoteMemoryToRegisterPass());
        Passes.run(*M.get());
    }

    // Run our custom CSE optimization pass
    if (!NoCSE) {
        CommonSubexpressionElimination(M.get());
    }

    //---------------------------------------------------------------------
    // Statistics Collection and Reporting
    //---------------------------------------------------------------------
    // Collect final module statistics and print them
    summarize(M.get());
    print_csv_file(OutputFilename);

    if (Verbose) {
        PrintStatistics(errs());
    }

    //---------------------------------------------------------------------
    // Verification and Output
    //---------------------------------------------------------------------
    // Verify that the resulting IR is valid (important for debugging)
    if (!NoCheck) {
        legacy::PassManager Passes;
        Passes.add(createVerifierPass());
        Passes.run(*M.get());
    }

    // Write the optimized module to the output file
    WriteBitcodeToFile(*M.get(), Out->os());
    Out->keep();

    return 0;
}

//-----------------------------------------------------------------------------
// Utility Functions
//-----------------------------------------------------------------------------

/**
 * @brief Collects module statistics
 * @param M Pointer to the LLVM module
 * 
 * Counts:
 * - Functions
 * - Instructions
 * - Load operations
 * - Store operations
 * 
 * This function traverses the entire module and collects basic statistics
 * about its structure. These statistics help evaluate the impact of our
 * optimization passes by providing a baseline count of each IR element type.
 */
static void summarize(Module *M) {
    // Iterate through each function in the module
    for (auto i = M->begin(); i != M->end(); i++) {
        // Count non-empty functions
        if (i->begin() != i->end()) {
            nFunctions++;
        }

        // Iterate through each basic block in the function
        for (auto j = i->begin(); j != i->end(); j++) {
            // Iterate through each instruction in the basic block
            for (auto k = j->begin(); k != j->end(); k++) {
                Instruction &I = *k;
                nInstructions++;
                
                // Count specific instruction types
                if (isa<LoadInst>(&I)) {
                    nLoads++;
                } else if (isa<StoreInst>(&I)) {
                    nStores++;
                }
            }
        }
    }
}

/**
 * @brief Writes statistics to CSV file
 * @param outputfile Base filename for output
 * 
 * This function writes all collected statistics to a CSV file
 * for further analysis. The CSV format makes it easy to import
 * the data into spreadsheet software or data analysis tools.
 */
static void print_csv_file(std::string outputfile) {
    std::ofstream stats(outputfile + ".stats");
    auto a = GetStatistics();
    for (auto p : a) {
        stats << p.first.str() << "," << p.second << std::endl;
    }
    stats.close();
}

//-----------------------------------------------------------------------------
// Optimization Functions
//-----------------------------------------------------------------------------

/**
 * @brief Performs Common Subexpression Elimination and related optimizations
 * @param M Pointer to the LLVM module
 * 
 * Implements:
 * - Dead code elimination
 * - Instruction simplification
 * - Common subexpression elimination
 * - Redundant load elimination
 * - Store-to-load forwarding
 * - Redundant store elimination
 * 
 * This is the main optimization function that implements a series of
 * complementary optimization passes. Each pass targets a different type of
 * redundancy in the IR, and they work together to eliminate wasted computation
 * and memory operations.
 */
static void CommonSubexpressionElimination(Module *M) {
    // Iterate over each function in the module
    for (auto &F : *M) {
        // Skip empty functions - nothing to optimize
        if (F.empty())
            continue;

        // Build the dominator tree for the function
        // A dominator tree is a key data structure for global optimizations
        // It helps determine which basic blocks must be executed before others
        DominatorTree DT;
        DT.recalculate(F);

        // ---------------------------------------------
        // Enhancement 1: Dead Code Elimination
        // ---------------------------------------------
        // Dead code elimination removes instructions that have no impact
        // on the program's observable behavior. This includes unused
        // calculations and safe-to-remove operations.
        for (auto &BB : F) {
            auto I = BB.begin();
            while (I != BB.end()) {
                Instruction &Inst = *I;
                bool isDead = false;

                // An instruction is potentially dead if:
                // 1. It has no uses (no other instruction depends on its result)
                // 2. It's not a terminator (branch, return, etc.)
                // 3. It's not a PHI node (used for control flow convergence)
                if (Inst.use_empty() && !Inst.isTerminator() && !isa<PHINode>(Inst)) {
                    // For different instruction types, we apply specific safety rules
                    if (auto *LI = dyn_cast<LoadInst>(&Inst)) {
                        // Only non-volatile loads can be eliminated 
                        // (volatile loads might have side effects)
                        isDead = !LI->isVolatile();
                    } else if (isa<StoreInst>(&Inst)) {
                        // Stores are never considered dead (they modify memory state)
                        isDead = false;
                    } else if (auto *CI = dyn_cast<CallInst>(&Inst)) {
                        // Only call instructions without side effects can be eliminated
                        // (e.g., pure function calls with unused results)
                        isDead = !CI->mayHaveSideEffects();
                    } else {
                        // Other instructions can be eliminated if they don't have side effects
                        // (e.g., arithmetic operations with unused results)
                        isDead = !Inst.mayHaveSideEffects();
                    }
                }

                // If the instruction is dead, remove it and update statistics
                if (isDead) {
                    Instruction *DeadInst = &*I;
                    ++I;  // Advance iterator before removing the instruction
                    DeadInst->eraseFromParent();
                    ++CSEDead;  // Increment the dead code elimination counter
                } else {
                    ++I;  // Just advance the iterator if we don't remove anything
                }
            }
        }

        // ---------------------------------------------
        // Enhancement 2: Simplify Instructions
        // ---------------------------------------------
        // Instruction simplification replaces complex instructions with
        // simpler equivalents. This includes constant folding, algebraic
        // simplifications, and other local optimizations.
        for (auto &BB : F) {
            auto I = BB.begin();
            while (I != BB.end()) {
                Instruction &Inst = *I;
                
                // Try to simplify the instruction using LLVM's built-in simplifier
                // This handles constant folding, strength reduction, and many other
                // algebraic simplifications automatically
                Value *SimplifiedValue = simplifyInstruction(&Inst, M->getDataLayout());

                // If simplification succeeded and produced a different value
                if (SimplifiedValue && SimplifiedValue != &Inst) {
                    // Replace all uses of the original instruction with the simplified value
                    Inst.replaceAllUsesWith(SimplifiedValue);
                    Instruction *ToErase = &*I;
                    ++I;  // Advance iterator before removing the instruction
                    ToErase->eraseFromParent();
                    ++CSESimplify;  // Increment the simplification counter
                } else {
                    ++I;  // Just advance the iterator if we don't simplify anything
                }
            }
        }

        // ---------------------------------------------
        // Common Subexpression Elimination (CSE)
        // ---------------------------------------------
        // CSE identifies instructions that compute the same value and
        // eliminates the redundant computations. This implementation uses
        // the dominator tree to find and eliminate global redundancies.
        
        // First, collect all basic blocks in pre-order traversal of the dominator tree
        // This ordering ensures that when we process a block, all blocks that dominate it
        // have already been processed
        std::vector<BasicBlock*> BBs;
        std::function<void(DomTreeNode*)> traverseDomTree = [&](DomTreeNode* Node) {
            if (!Node) return;
            BBs.push_back(Node->getBlock());
            for (auto *Child : *Node)
                traverseDomTree(Child);
        };

        traverseDomTree(DT.getRootNode());

        // For each basic block in dominator tree pre-order
        for (BasicBlock *BB : BBs) {
            // For each instruction in the block
            for (auto I = BB->begin(); I != BB->end(); ++I) {
                Instruction &Inst = *I;

                // Skip instructions that we can't safely analyze or eliminate
                // This includes instructions with side effects, memory operations,
                // terminators, PHI nodes, and allocations
                if (Inst.mayHaveSideEffects() || Inst.mayReadFromMemory() ||
                    Inst.isTerminator() || isa<PHINode>(Inst) || isa<AllocaInst>(Inst)) {
                    continue;
                }

                // Look for redundant instructions in basic blocks dominated by the current block
                // If a block is dominated by the current block, it means the current block
                // always executes before it, so it's safe to reuse the computation
                for (auto *DomBB : BBs) {
                    // Skip the current block and blocks not dominated by the current block
                    if (DomBB == BB || !DT.dominates(BB, DomBB)) {
                        continue;
                    }

                    // Look for identical instructions in the dominated block
                    auto J = DomBB->begin();
                    while (J != DomBB->end()) {
                        Instruction &DomInst = *J;

                        // If the instructions are identical (but not the same instruction)
                        if (&Inst != &DomInst && Inst.isIdenticalTo(&DomInst)) {
                            // Replace all uses of the dominated instruction with the dominating one
                            DomInst.replaceAllUsesWith(&Inst);
                            Instruction *ToErase = &*J;
                            ++J;  // Advance iterator before removing the instruction
                            ToErase->eraseFromParent();
                            ++CSEElim;  // Increment the CSE counter
                        } else {
                            ++J;  // Just advance the iterator if no match
                        }
                    }
                }
            }
        }

        // ---------------------------------------------
        // Enhancement 3: Eliminate Redundant Loads
        // ---------------------------------------------
        // This pass eliminates redundant load instructions within a basic block.
        // If we load from the same address twice without intervening stores,
        // we can reuse the result of the first load.
        for (auto &BB : F) {
            for (auto I = BB.begin(); I != BB.end(); ++I) {
                // Look for load instructions
                if (auto *LI = dyn_cast<LoadInst>(&*I)) {
                    // Skip volatile loads (they might have side effects)
                    if (LI->isVolatile()) continue;

                    // Record the address and type of the load
                    Value *LoadAddress = LI->getPointerOperand();
                    Type *LoadType = LI->getType();

                    // Look ahead for redundant loads
                    auto J = std::next(I);
                    while (J != BB.end()) {
                        // Stop if we hit a store instruction (could modify the loaded value)
                        if (isa<StoreInst>(&*J)) break;
                        
                        // Stop if we hit a call with side effects (could modify memory)
                        if (auto *CI = dyn_cast<CallInst>(&*J)) {
                            if (CI->mayHaveSideEffects()) break;
                        }

                        // Check if this is a redundant load from the same address
                        if (auto *RedundantLI = dyn_cast<LoadInst>(&*J)) {
                            if (!RedundantLI->isVolatile() &&
                                RedundantLI->getPointerOperand() == LoadAddress &&
                                RedundantLI->getType() == LoadType) {

                                // Replace all uses of the redundant load with the original load
                                RedundantLI->replaceAllUsesWith(LI);
                                Instruction *ToErase = &*J;
                                ++J;  // Advance iterator before removing the instruction
                                ToErase->eraseFromParent();
                                ++CSELdElim;  // Increment the redundant load elimination counter
                                continue;
                            }
                        }
                        ++J;  // Advance to the next instruction
                    }
                }
            }
        }

        // ---------------------------------------------
        // Enhancement 4: Eliminate Redundant Stores (and Loads)
        // ---------------------------------------------
        // This pass performs two related optimizations:
        // 1. Store-to-load forwarding: If we store a value and then load it
        //    without any intervening memory operations, we can use the stored
        //    value directly instead of loading it.
        // 2. Redundant store elimination: If we store to the same address twice
        //    without any intervening reads, the first store is redundant.
        for (auto &BB : F) {
            auto I = BB.begin();
            while (I != BB.end()) {
                // Look for store instructions
                if (auto *SI = dyn_cast<StoreInst>(&*I)) {
                    // Record details about the store
                    Value *StoreAddress = SI->getPointerOperand();
                    Value *StoreValue = SI->getValueOperand();
                    Type *StoreValueType = StoreValue->getType();
                    bool isVolatile = SI->isVolatile();

                    auto J = std::next(I);
                    bool erased = false;

                    // Look ahead for redundant stores or loads from the same address
                    while (J != BB.end()) {
                        // Check for loads from the same address (store-to-load forwarding)
                        if (auto *LI = dyn_cast<LoadInst>(&*J)) {
                            if (!LI->isVolatile() &&
                                LI->getPointerOperand() == StoreAddress &&
                                LI->getType() == StoreValueType) {

                                // Replace the load with the stored value directly
                                LI->replaceAllUsesWith(StoreValue);
                                Instruction *ToErase = &*J;
                                ++J;  // Advance iterator before removing the instruction
                                ToErase->eraseFromParent();
                                ++CSEStore2Load;  // Increment the store-to-load forwarding counter
                                continue;
                            }
                        }
                        // Check for redundant stores to the same address
                        else if (auto *NextSI = dyn_cast<StoreInst>(&*J)) {
                            if (!isVolatile &&
                                NextSI->getPointerOperand() == StoreAddress &&
                                NextSI->getValueOperand()->getType() == StoreValueType) {

                                // The current store is redundant, remove it
                                Instruction *ToErase = &*I;
                                ++I;  // Advance iterator before removing the instruction
                                ToErase->eraseFromParent();
                                ++CSEStElim;  // Increment the redundant store elimination counter
                                erased = true;
                                break;
                            }
                        }

                        // Stop if we hit any instruction that might read from or write to memory
                        // This is a conservative approach to ensure correctness
                        if (J->mayReadFromMemory() || J->mayWriteToMemory()) {
                            break;
                        }

                        ++J;  // Advance to the next instruction
                    }

                    // If we didn't erase the current instruction, advance the iterator
                    if (!erased) {
                        ++I;
                    }
                } else {
                    ++I;  // Not a store instruction, just advance the iterator
                }
            }
        }
    }
}