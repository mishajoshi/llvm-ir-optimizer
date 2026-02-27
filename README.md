# LLVM IR Optimizer

## Overview

This project implements a simple LLVM IR optimizer developed as part of a compilers course. The tool operates on LLVM bitcode (`.bc`) files and applies several redundancy elimination techniques at the intermediate representation level.

The optimizer includes:

- Common Subexpression Elimination (CSE)
- Dead Code Elimination
- Instruction Simplification
- Redundant load elimination
- Store-to-load forwarding
- Redundant store elimination

---

## Implementation

The optimizer is written in C++ using LLVM’s C++ API. It processes LLVM bitcode modules and performs optimization passes directly on the IR.

### Optimization Pipeline

1. Optional memory-to-register promotion (`mem2reg`)
2. Dead code elimination
3. Instruction simplification using `simplifyInstruction`
4. Dominator-tree-based global CSE
5. Redundant load elimination within basic blocks
6. Store-to-load forwarding
7. Redundant store elimination
8. Optional IR verification

---

## Analysis Techniques Used

- Dominator tree construction
- Instruction equivalence checks (`isIdenticalTo`)
- Side-effect safety checks
- Memory read/write dependency checks
- LLVM IR traversal at module, function, and basic block levels

---

## Statistics

The optimizer collects statistics using LLVM’s `Statistic` framework, including:

- Function count
- Instruction count
- Load/store count
- Eliminated instructions
- Simplifications performed
- Memory optimizations applied

Statistics are written to a `.stats` CSV file.

---

## Build Requirements

- LLVM development libraries installed
- C++17 compatible compiler

Example build command:

```bash
clang++ optimizer.cpp `llvm-config --cxxflags --ldflags --system-libs --libs core analysis bitwriter irreader` -o optimizer