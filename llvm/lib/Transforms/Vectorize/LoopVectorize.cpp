//===- LoopVectorize.cpp - A Loop Vectorizer ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This is the LLVM loop vectorizer. This pass modifies 'vectorizable' loops
// and generates target-independent LLVM-IR.
// The vectorizer uses the TargetTransformInfo analysis to estimate the costs
// of instructions in order to estimate the profitability of vectorization.
//
// The loop vectorizer combines consecutive loop iterations into a single
// 'wide' iteration. After this transformation the index is incremented
// by the SIMD vector width, and not by one.
//
// This pass has four parts:
// 1. The main loop pass that drives the different parts.
// 2. LoopVectorizationLegality - A unit that checks for the legality
//    of the vectorization.
// 3. LoopVectorizationPlanner - A unit that builds VPlans for the candidate
//    vectorization factors, selects the best one and executes it to generate
//    the vector code.
// 4. LoopVectorizationCostModel - A unit that checks for the profitability
//    of vectorization. It decides on the optimal vector width, which
//    can be one, if vectorization is not profitable.
//
// There is a development effort going on to migrate loop vectorizer to the
// VPlan infrastructure and to introduce outer loop vectorization support (see
// docs/VectorizationPlan.rst and
// http://lists.llvm.org/pipermail/llvm-dev/2017-December/119523.html). For this
// purpose, we temporarily introduced the VPlan-native vectorization path: an
// alternative vectorization path that is natively implemented on top of the
// VPlan infrastructure. See EnableVPlanNativePath for enabling.
//
//===----------------------------------------------------------------------===//
//
// The reduction-variable vectorization is based on the paper:
//  D. Nuzman and R. Henderson. Multi-platform Auto-vectorization.
//
// Variable uniformity checks are inspired by:
//  Karrenberg, R. and Hack, S. Whole Function Vectorization.
//
// The interleaved access vectorization is based on the paper:
//  Dorit Nuzman, Ira Rosen and Ayal Zaks.  Auto-Vectorization of Interleaved
//  Data for SIMD
//
// Other ideas/concepts are from:
//  A. Zaks and D. Nuzman. Autovectorization in GCC-two years later.
//
//  S. Maleki, Y. Gao, M. Garzaran, T. Wong and D. Padua.  An Evaluation of
//  Vectorizing Compilers.
//
//===----------------------------------------------------------------------===//

#include "llvm/Transforms/Vectorize/LoopVectorize.h"
#include "LoopVectorizationPlanner.h"
#include "VPRecipeBuilder.h"
#include "VPlan.h"
#include "VPlanAnalysis.h"
#include "VPlanCFG.h"
#include "VPlanHelpers.h"
#include "VPlanPatternMatch.h"
#include "VPlanTransforms.h"
#include "VPlanUtils.h"
#include "VPlanVerifier.h"
#include "VectorizeOptions.h"
#include "llvm/ADT/APInt.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/Hashing.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/ADT/iterator_range.h"
#include "llvm/Analysis/AliasAnalysis.h"
#include "llvm/Analysis/AssumptionCache.h"
#include "llvm/Analysis/BasicAliasAnalysis.h"
#include "llvm/Analysis/BlockFrequencyInfo.h"
#include "llvm/Analysis/BranchProbabilityInfo.h"
#include "llvm/Analysis/CFG.h"
#include "llvm/Analysis/CodeMetrics.h"
#include "llvm/Analysis/ConstantFolding.h"
#include "llvm/Analysis/CycleAnalysis.h"
#include "llvm/Analysis/DemandedBits.h"
#include "llvm/Analysis/DomTreeUpdater.h"
#include "llvm/Analysis/GlobalsModRef.h"
#include "llvm/Analysis/Loads.h"
#include "llvm/Analysis/LoopAccessAnalysis.h"
#include "llvm/Analysis/LoopAnalysisManager.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Analysis/LoopIterator.h"
#include "llvm/Analysis/OptimizationRemarkEmitter.h"
#include "llvm/Analysis/ProfileSummaryInfo.h"
#include "llvm/Analysis/ScalarEvolution.h"
#include "llvm/Analysis/ScalarEvolutionExpressions.h"
#include "llvm/Analysis/ScalarEvolutionPatternMatch.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/Analysis/TargetTransformInfo.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/Analysis/VectorUtils.h"
#include "llvm/IR/Attributes.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Constant.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DataLayout.h"
#include "llvm/IR/DebugInfo.h"
#include "llvm/IR/DebugLoc.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/IR/MDBuilder.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Operator.h"
#include "llvm/IR/PatternMatch.h"
#include "llvm/IR/ProfDataUtils.h"
#include "llvm/IR/Type.h"
#include "llvm/IR/Use.h"
#include "llvm/IR/User.h"
#include "llvm/IR/Value.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/InstructionCost.h"
#include "llvm/Support/MathExtras.h"
#include "llvm/Support/NativeFormatting.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/BasicBlockUtils.h"
#include "llvm/Transforms/Utils/InjectTLIMappings.h"
#include "llvm/Transforms/Utils/Local.h"
#include "llvm/Transforms/Utils/LoopSimplify.h"
#include "llvm/Transforms/Utils/LoopUtils.h"
#include "llvm/Transforms/Utils/LoopVersioning.h"
#include "llvm/Transforms/Utils/ScalarEvolutionExpander.h"
#include "llvm/Transforms/Utils/SizeOpts.h"
#include "llvm/Transforms/Utils/ValueMapper.h"
#include "llvm/Transforms/Vectorize/LoopVectorizationLegality.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

using namespace llvm;
using namespace SCEVPatternMatch;
using namespace LoopVectorizationUtils;

#define LV_NAME "loop-vectorize"
#define DEBUG_TYPE LV_NAME

#ifndef NDEBUG
const char VerboseDebug[] = DEBUG_TYPE "-verbose";
#endif

STATISTIC(LoopsVectorized, "Number of loops vectorized");
STATISTIC(LoopsAnalyzed, "Number of loops analyzed for vectorization");
STATISTIC(LoopsEpilogueVectorized, "Number of epilogues vectorized");
STATISTIC(LoopsEarlyExitVectorized, "Number of early exit loops vectorized");
STATISTIC(LoopsPartialAliasVectorized,
          "Number of partial aliasing loops vectorized");

static cl::opt<ElementCount> EpilogueVectorizationForceVF(
    "epilogue-vectorization-force-VF", cl::init(ElementCount::getFixed(1)),
    cl::Hidden,
    cl::desc("When epilogue vectorization is enabled, and a value greater than "
             "1 is specified, forces the given VF for all applicable epilogue "
             "loops. Note: This allows all scalable VFs >= vscale x 1."));

// Returns true if the epilogue VF has been set to a non-zero value other than
// VF=1 (scalar).
static bool hasForcedEpilogueVF() {
  return EpilogueVectorizationForceVF.isNonZero() &&
         EpilogueVectorizationForceVF != ElementCount::getFixed(1);
}

// Likelyhood of bypassing the vectorized loop because there are zero trips left
// after prolog. See `emitIterationCountCheck`.
static constexpr uint32_t MinItersBypassWeights[] = {1, 127};

/// A version of ScalarEvolution::getSmallConstantTripCount that returns an
/// ElementCount to include loops whose trip count is a function of vscale.
static ElementCount getSmallConstantTripCount(ScalarEvolution *SE,
                                              const Loop *L) {
  if (unsigned ExpectedTC = SE->getSmallConstantTripCount(L))
    return ElementCount::getFixed(ExpectedTC);

  const SCEV *BTC = SE->getBackedgeTakenCount(L);
  if (isa<SCEVCouldNotCompute>(BTC))
    return ElementCount::getFixed(0);

  const SCEV *ExitCount = SE->getTripCountFromExitCount(BTC, BTC->getType(), L);
  if (isa<SCEVVScale>(ExitCount))
    return ElementCount::getScalable(1);

  const APInt *Scale;
  if (match(ExitCount, m_scev_Mul(m_scev_APInt(Scale), m_SCEVVScale())))
    if (cast<SCEVMulExpr>(ExitCount)->hasNoUnsignedWrap())
      if (Scale->getActiveBits() <= 32)
        return ElementCount::getScalable(Scale->getZExtValue());

  return ElementCount::getFixed(0);
}

/// Get the maximum trip count for \p L from the SCEV unsigned range, excluding
/// zero from the range. Only valid when not folding the tail, as the minimum
/// iteration count check guards against a zero trip count. Returns 0 if
/// unknown.
static unsigned getMaxTCFromNonZeroRange(PredicatedScalarEvolution &PSE,
                                         Loop *L) {
  const SCEV *BTC = PSE.getBackedgeTakenCount();
  if (isa<SCEVCouldNotCompute>(BTC))
    return 0;
  ScalarEvolution *SE = PSE.getSE();
  const SCEV *TripCount = SE->getTripCountFromExitCount(BTC, BTC->getType(), L);
  ConstantRange TCRange =
      SE->getUnsignedRange(SE->applyLoopGuards(TripCount, L));
  APInt MaxTCFromRange = TCRange.getUnsignedMax();
  if (!MaxTCFromRange.isZero() && MaxTCFromRange.getActiveBits() <= 32)
    return MaxTCFromRange.getZExtValue();
  return 0;
}

/// Returns "best known" trip count, which is either a valid positive trip count
/// or std::nullopt when an estimate cannot be made (including when the trip
/// count would overflow), for the specified loop \p L as defined by the
/// following procedure:
///   1) Returns exact trip count if it is known.
///   2) Returns expected trip count according to profile data if any.
///   3) Returns upper bound estimate if known, if \p CanUseConstantMax, and
///      if \p ComputeUpperBoundOnly is false.
///   4) Returns the maximum trip count from the SCEV range excluding zero,
///      if \p CanUseConstantMax and \p CanExcludeZeroTrips.
///   5) Returns std::nullopt if all of the above failed.
static std::optional<ElementCount> getSmallBestKnownTC(
    const VectorizeOptions &Opts, PredicatedScalarEvolution &PSE, Loop *L,
    bool CanUseConstantMax = true, bool CanExcludeZeroTrips = false,
    bool ComputeUpperBoundOnly = false) {
  // Check if exact trip count is known.
  if (auto ExpectedTC = getSmallConstantTripCount(PSE.getSE(), L))
    return ExpectedTC;

  // Check if there is an expected trip count available from profile data.
  // An estimate of zero means the loop is estimated not to be entered; it is
  // not a usable trip count for the profitability decisions below (and would
  // e.g. divide by zero when scaling runtime check cost), so treat it as
  // unknown.
  if (Opts.loop_vectorize_with_block_frequency && !ComputeUpperBoundOnly)
    if (unsigned EstimatedTC = getLoopEstimatedTripCount(L).value_or(0))
      return ElementCount::getFixed(EstimatedTC);

  if (!CanUseConstantMax)
    return std::nullopt;

  // Check if upper bound estimate is known.
  if (unsigned ExpectedTC = PSE.getSmallConstantMaxTripCount())
    return ElementCount::getFixed(ExpectedTC);

  // Get the maximum trip count from the SCEV range excluding zero. This is
  // only safe when not folding the tail, as the minimum iteration count check
  // prevents entering the vector loop with a zero trip count.
  if (CanUseConstantMax && CanExcludeZeroTrips)
    if (unsigned RefinedTC = getMaxTCFromNonZeroRange(PSE, L))
      return ElementCount::getFixed(RefinedTC);

  return std::nullopt;
}

namespace {
using SCEV2ValueTy = DenseMap<const SCEV *, Value *>;
} // namespace

namespace llvm {

AnalysisKey ShouldRunExtraVectorPasses::Key;

} // end namespace llvm

/// Look for a meaningful debug location on the instruction or its operands.
static DebugLoc getDebugLocFromInstOrOperands(Instruction *I) {
  if (!I)
    return DebugLoc::getUnknown();

  DebugLoc Empty;
  if (I->getDebugLoc() != Empty)
    return I->getDebugLoc();

  for (Use &Op : I->operands()) {
    if (Instruction *OpInst = dyn_cast<Instruction>(Op))
      if (OpInst->getDebugLoc() != Empty)
        return OpInst->getDebugLoc();
  }

  return I->getDebugLoc();
}

namespace llvm {

// Loop vectorization cost-model hints how the epilogue/tail loop should be
// lowered.
enum EpilogueLowering {

  // The default: allowing epilogues.
  CM_EpilogueAllowed,

  // Vectorization with OptForSize: don't allow epilogues.
  CM_EpilogueNotAllowedOptSize,

  // A special case for loops with a very small trip count: they are vectorized
  // only if no scalar epilogue is required, ensuring the vectorized loop body
  // is the dominant cost without scalar epilogue overheads.
  CM_EpilogueNotAllowedLowTripLoop,

  // Loop hint indicating an epilogue is undesired, apply tail folding.
  CM_EpilogueNotNeededFoldTail,

  // Directive indicating we must either fold the epilogue/tail or not vectorize
  CM_EpilogueNotAllowedFoldTail
};

enum class AliasMaskingStatus { NotDecided, Disabled, Enabled };

/// LoopVectorizationCostModel - estimates the expected speedups due to
/// vectorization.
/// In many cases vectorization is not profitable. This can happen because of
/// a number of reasons. In this class we mainly attempt to predict the
/// expected speedup/slowdowns due to the supported instruction set. We use the
/// TargetTransformInfo to query the different backends for the cost of
/// different operations.
class LoopVectorizationCostModel {
  friend class LoopVectorizationPlanner;

public:
  LoopVectorizationCostModel(EpilogueLowering SEL, Loop *L,
                             PredicatedScalarEvolution &PSE, LoopInfo *LI,
                             LoopVectorizationLegality *Legal,
                             const TargetTransformInfo &TTI,
                             const TargetLibraryInfo *TLI, AssumptionCache *AC,
                             OptimizationRemarkEmitter *ORE,
                             std::function<BlockFrequencyInfo &()> GetBFI,
                             const Function *F, InterleavedAccessInfo &IAI,
                             VFSelectionContext &Config)
      : Opts(Config.getOpts()), Config(Config), EpilogueLoweringStatus(SEL),
        TheLoop(L), PSE(PSE), LI(LI), Legal(Legal), TTI(TTI), TLI(TLI), AC(AC),
        ORE(ORE), GetBFI(GetBFI), TheFunction(F), InterleaveInfo(IAI) {}

  /// \return An upper bound for the vectorization factors (both fixed and
  /// scalable). If the factors are 0, vectorization and interleaving should be
  /// avoided up front.
  FixedScalableVFPair computeMaxVF(ElementCount UserVF, unsigned UserIC);

  /// Memory access instruction may be vectorized in more than one way.
  /// Form of instruction after vectorization depends on cost.
  /// This function takes cost-based decisions for Load/Store instructions
  /// and collects them in a map. This decisions map is used for building
  /// the lists of loop-uniform and loop-scalar instructions.
  /// The calculated cost is saved with widening decision in order to
  /// avoid redundant calculations.
  void setCostBasedWideningDecision(ElementCount VF);

  /// Collect values we want to ignore in the cost model.
  void collectValuesToIgnore();

  /// \returns True if it is more profitable to scalarize instruction \p I for
  /// vectorization factor \p VF.
  bool isProfitableToScalarize(Instruction *I, ElementCount VF) const {
    assert(VF.isVector() &&
           "Profitable to scalarize relevant only for VF > 1.");
    assert(
        TheLoop->isInnermost() &&
        "cost-model should not be used for outer loops (in VPlan-native path)");

    auto Scalars = InstsToScalarize.find(VF);
    assert(Scalars != InstsToScalarize.end() &&
           "VF not yet analyzed for scalarization profitability");
    return Scalars->second.contains(I);
  }

  /// Returns true if \p I is known to be uniform after vectorization.
  bool isUniformAfterVectorization(Instruction *I, ElementCount VF) const {
    assert(
        TheLoop->isInnermost() &&
        "cost-model should not be used for outer loops (in VPlan-native path)");

    // If VF is scalar, then all instructions are trivially uniform.
    if (VF.isScalar())
      return true;

    // Pseudo probes must be duplicated per vector lane so that the
    // profiled loop trip count is not undercounted.
    if (isa<PseudoProbeInst>(I))
      return false;

    auto UniformsPerVF = Uniforms.find(VF);
    assert(UniformsPerVF != Uniforms.end() &&
           "VF not yet analyzed for uniformity");
    return UniformsPerVF->second.count(I);
  }

  /// Returns true if \p I is known to be scalar after vectorization.
  bool isScalarAfterVectorization(Instruction *I, ElementCount VF) const {
    assert(
        TheLoop->isInnermost() &&
        "cost-model should not be used for outer loops (in VPlan-native path)");
    if (VF.isScalar())
      return true;

    auto ScalarsPerVF = Scalars.find(VF);
    assert(ScalarsPerVF != Scalars.end() &&
           "Scalar values are not calculated for VF");
    return ScalarsPerVF->second.count(I);
  }

  /// \returns True if instruction \p I can be truncated to a smaller bitwidth
  /// for vectorization factor \p VF.
  bool canTruncateToMinimalBitwidth(Instruction *I, ElementCount VF) const {
    const auto &MinBWs = Config.getMinimalBitwidths();
    // Truncs must truncate at most to their destination type.
    if (isa_and_nonnull<TruncInst>(I) && MinBWs.contains(I) &&
        I->getType()->getScalarSizeInBits() < MinBWs.lookup(I))
      return false;
    return VF.isVector() && MinBWs.contains(I) &&
           !isProfitableToScalarize(I, VF) &&
           !isScalarAfterVectorization(I, VF);
  }

  /// Decision that was taken during cost calculation for memory instruction.
  enum InstWidening {
    CM_Unknown,
    CM_Widen,         // For consecutive accesses with stride +1.
    CM_Widen_Reverse, // For consecutive accesses with stride -1.
    CM_Interleave,
    CM_GatherScatter,
    CM_Scalarize,
    /// A widening decision that has been invalidated after replacing the
    /// corresponding recipe during VPlan transforms.
    /// TODO: Remove once the legacy exit cost computation is retired.
    CM_InvalidatedDecision
  };

#ifndef NDEBUG
  static constexpr StringLiteral getInstWideningStr(InstWidening W) {
    constexpr StringLiteral WideningStr[] = {
        "Unknown",       "Widen",     "Widen_Reverse",      "Interleave",
        "GatherScatter", "Scalarize", "InvalidatedDecision"};
    return WideningStr[W];
  }
#endif

  /// Save vectorization decision \p W and \p Cost taken by the cost model for
  /// instruction \p I and vector width \p VF.
  void setWideningDecision(Instruction *I, ElementCount VF, InstWidening W,
                           InstructionCost Cost) {
    assert(VF.isVector() && "Expected VF >=2");
    LLVM_DEBUG(dbgs() << "LV: Setting widening decision to "
                      << getInstWideningStr(W) << " for VF " << VF
                      << " and instruction: " << *I << '\n');
    WideningDecisions[{I, VF}] = {W, Cost};
  }

  /// Save vectorization decision \p W and \p Cost taken by the cost model for
  /// interleaving group \p Grp and vector width \p VF.
  void setWideningDecision(const InterleaveGroup<Instruction> *Grp,
                           ElementCount VF, InstWidening W,
                           InstructionCost Cost) {
    assert(VF.isVector() && "Expected VF >=2");
    /// Broadcast this decicion to all instructions inside the group.
    /// When interleaving, the cost will only be assigned one instruction, the
    /// insert position. For other cases, add the appropriate fraction of the
    /// total cost to each instruction. This ensures accurate costs are used,
    /// even if the insert position instruction is not used.
    InstructionCost InsertPosCost = Cost;
    InstructionCost OtherMemberCost = 0;
    if (W != CM_Interleave)
      OtherMemberCost = InsertPosCost = Cost / Grp->getNumMembers();
    ;
    for (auto *I : Grp->members()) {
      LLVM_DEBUG(dbgs() << "LV: Setting widening decision to "
                        << getInstWideningStr(W) << " for VF " << VF
                        << " and instruction: " << *I << '\n');
      if (Grp->getInsertPos() == I)
        WideningDecisions[{I, VF}] = {W, InsertPosCost};
      else
        WideningDecisions[{I, VF}] = {W, OtherMemberCost};
    }
  }

  /// Return the cost model decision for the given instruction \p I and vector
  /// width \p VF. Return CM_Unknown if this instruction did not pass
  /// through the cost modeling.
  InstWidening getWideningDecision(Instruction *I, ElementCount VF) const {
    assert(VF.isVector() && "Expected VF to be a vector VF");
    assert(
        TheLoop->isInnermost() &&
        "cost-model should not be used for outer loops (in VPlan-native path)");

    std::pair<Instruction *, ElementCount> InstOnVF(I, VF);
    auto Itr = WideningDecisions.find(InstOnVF);
    if (Itr == WideningDecisions.end())
      return CM_Unknown;
    return Itr->second.first;
  }

  /// Return the vectorization cost for the given instruction \p I and vector
  /// width \p VF.
  InstructionCost getWideningCost(Instruction *I, ElementCount VF) {
    assert(VF.isVector() && "Expected VF >=2");
    std::pair<Instruction *, ElementCount> InstOnVF(I, VF);
    assert(WideningDecisions.contains(InstOnVF) &&
           "The cost is not calculated");
    return WideningDecisions[InstOnVF].second;
  }

  /// Return True if instruction \p I is an optimizable truncate whose operand
  /// is an induction variable. Such a truncate will be removed by adding a new
  /// induction variable with the destination type.
  bool isOptimizableIVTruncate(Instruction *I, ElementCount VF) {
    // If the instruction is not a truncate, return false.
    auto *Trunc = dyn_cast<TruncInst>(I);
    if (!Trunc)
      return false;

    // Get the source and destination types of the truncate.
    Type *SrcTy = toVectorTy(Trunc->getSrcTy(), VF);
    Type *DestTy = toVectorTy(Trunc->getDestTy(), VF);

    // If the truncate is free for the given types, return false. Replacing a
    // free truncate with an induction variable would add an induction variable
    // update instruction to each iteration of the loop. We exclude from this
    // check the primary induction variable since it will need an update
    // instruction regardless.
    Value *Op = Trunc->getOperand(0);
    if (Op != Legal->getPrimaryInduction() && TTI.isTruncateFree(SrcTy, DestTy))
      return false;

    // If the truncated value is not an induction variable, return false.
    return Legal->isInductionPhi(Op);
  }

  /// Collects the instructions to scalarize for each predicated instruction in
  /// the loop.
  void collectInstsToScalarize(ElementCount VF);

  /// Collect values that will not be widened, including Uniforms, Scalars, and
  /// Instructions to Scalarize for the given \p VF.
  /// The sets depend on CM decision for Load/Store instructions
  /// that may be vectorized as interleave, gather-scatter or scalarized.
  /// Also make a decision on what to do about call instructions in the loop
  /// at that VF -- scalarize, call a known vector routine, or call a
  /// vector intrinsic.
  void collectNonVectorizedAndSetWideningDecisions(ElementCount VF) {
    // Do the analysis once.
    if (VF.isScalar() || Uniforms.contains(VF))
      return;
    setCostBasedWideningDecision(VF);
    collectLoopUniforms(VF);
    collectLoopScalars(VF);
    collectInstsToScalarize(VF);
  }

  /// Given costs for both strategies, return true if the scalar predication
  /// lowering should be used for div/rem.  This incorporates an override
  /// option so it is not simply a cost comparison.
  bool isDivRemScalarWithPredication(InstructionCost ScalarCost,
                                     InstructionCost MaskedCost) const {
    return !valueOr(Opts.force_widen_divrem_via_masked_intrinsic,
                    !(ScalarCost < MaskedCost));
  }

  /// Returns true if \p I is an instruction which requires predication and
  /// for which our chosen predication strategy is scalarization (i.e. we
  /// don't have an alternate strategy such as masking available).
  /// \p VF is the vectorization factor that will be used to vectorize \p I.
  bool isScalarWithPredication(Instruction *I, ElementCount VF);

  /// Wrapper function for LoopVectorizationLegality::isMaskRequired,
  /// that passes the Instruction \p I and if we fold tail.
  bool isMaskRequired(Instruction *I) const;

  /// Returns true if \p I is an instruction that needs to be predicated
  /// at runtime.  The result is independent of the predication mechanism.
  /// Superset of instructions that return true for isScalarWithPredication.
  bool isPredicatedInst(Instruction *I) const;

  /// A helper function that returns how much we should divide the cost of a
  /// predicated block by. Typically this is the reciprocal of the block
  /// probability, i.e. if we return X we are assuming the predicated block will
  /// execute once for every X iterations of the loop header so the block should
  /// only contribute 1/X of its cost to the total cost calculation, but when
  /// optimizing for code size it will just be 1 as code size costs don't depend
  /// on execution probabilities.
  ///
  /// Note that if a block wasn't originally predicated but was predicated due
  /// to tail folding, the divisor will still be 1 because it will execute for
  /// every iteration of the loop header.
  inline uint64_t
  getPredBlockCostDivisor(TargetTransformInfo::TargetCostKind CostKind,
                          const BasicBlock *BB);

  /// Returns true if an artificially high cost for emulated masked memrefs
  /// should be used.
  bool useEmulatedMaskMemRefHack(Instruction *I, ElementCount VF) const;

  /// Return the costs for our two available strategies for lowering a
  /// div/rem operation which requires speculating at least one lane.
  /// First result is for scalarization (will be invalid for scalable
  /// vectors); second is for the masked intrinsic strategy.
  std::pair<InstructionCost, InstructionCost>
  getDivRemSpeculationCost(Instruction *I, ElementCount VF);

  /// If \p I is a memory instruction with a consecutive pointer that can be
  /// widened, returns the widening kind (CM_Widen or CM_Widen_Reverse) and
  /// std::nullopt otherwise.
  std::optional<InstWidening> memoryInstructionCanBeWidened(Instruction *I,
                                                            ElementCount VF);

  /// Returns true if \p I is a memory instruction in an interleaved-group
  /// of memory accesses that can be vectorized with wide vector loads/stores
  /// and shuffles.
  bool interleavedAccessCanBeWidened(Instruction *I, ElementCount VF) const;

  /// Returns true if the target machine supports masked loads or stores
  /// for \p I's data type and alignment. The caller must ensure the access is
  /// consecutive or part of an interleave group.
  bool isLegalMaskedLoadOrStore(Instruction *I, ElementCount VF) const;

  /// Returns true if the target machine supports gather or scatter for \p I's
  /// data type and alignment.
  bool isLegalGatherOrScatter(Instruction *I, ElementCount VF) const;

  /// Check if \p Instr belongs to any interleaved access group.
  bool isAccessInterleaved(Instruction *Instr) const {
    return InterleaveInfo.isInterleaved(Instr);
  }

  /// Get the interleaved access group that \p Instr belongs to.
  const InterleaveGroup<Instruction> *
  getInterleavedAccessGroup(Instruction *Instr) const {
    return InterleaveInfo.getInterleaveGroup(Instr);
  }

  /// Returns true if we're required to use a scalar epilogue for at least
  /// the final iteration of the original loop.
  bool requiresScalarEpilogue(bool IsVectorizing) const {
    if (!isEpilogueAllowed()) {
      LLVM_DEBUG(dbgs() << "LV: Loop does not require scalar epilogue\n");
      return false;
    }
    // If we might exit from anywhere but the latch and early exit vectorization
    // is disabled, we must run the exiting iteration in scalar form.
    if (TheLoop->getExitingBlock() != TheLoop->getLoopLatch() &&
        !(Opts.enable_early_exit_vectorization &&
          Legal->hasUncountableEarlyExit())) {
      LLVM_DEBUG(dbgs() << "LV: Loop requires scalar epilogue: not exiting "
                           "from latch block\n");
      return true;
    }
    if (IsVectorizing && InterleaveInfo.requiresScalarEpilogue()) {
      LLVM_DEBUG(dbgs() << "LV: Loop requires scalar epilogue: "
                           "interleaved group requires scalar epilogue\n");
      return true;
    }
    LLVM_DEBUG(dbgs() << "LV: Loop does not require scalar epilogue\n");
    return false;
  }

  /// Returns true if an epilogue is allowed (e.g., not prevented by
  /// optsize or a loop hint annotation).
  bool isEpilogueAllowed() const {
    return EpilogueLoweringStatus == CM_EpilogueAllowed;
  }

  /// Returns the TailFoldingStyle that is best for the current loop.
  TailFoldingStyle getTailFoldingStyle() const {
    return ChosenTailFoldingStyle;
  }

  /// Selects and saves TailFoldingStyle.
  /// \param IsScalableVF true if scalable vector factors enabled.
  /// \param UserIC User specific interleave count.
  void setTailFoldingStyle(bool IsScalableVF, unsigned UserIC) {
    assert(ChosenTailFoldingStyle == TailFoldingStyle::None &&
           "Tail folding must not be selected yet.");
    if (!Legal->canFoldTailByMasking()) {
      ChosenTailFoldingStyle = TailFoldingStyle::None;
      return;
    }

    // Default to TTI preference, but allow command line override.
    ChosenTailFoldingStyle = Opts.force_tail_folding_style.value_or(
        TTI.getPreferredTailFoldingStyle());

    if (ChosenTailFoldingStyle != TailFoldingStyle::DataWithEVL)
      return;
    // Override EVL styles if needed.
    // FIXME: Investigate opportunity for fixed vector factor.
    bool EVLIsLegal = UserIC <= 1 && IsScalableVF &&
                      TTI.hasActiveVectorLength() &&
                      !Opts.enable_vplan_native_path;
    if (EVLIsLegal)
      return;
    // If for some reason EVL mode is unsupported, fallback to an epilogue
    // if it's allowed, or DataWithoutLaneMask otherwise.
    if (EpilogueLoweringStatus == CM_EpilogueAllowed ||
        EpilogueLoweringStatus == CM_EpilogueNotNeededFoldTail)
      ChosenTailFoldingStyle = TailFoldingStyle::None;
    else
      ChosenTailFoldingStyle = TailFoldingStyle::DataWithoutLaneMask;

    LLVM_DEBUG(
        dbgs() << "LV: Preference for VP intrinsics indicated. Will "
                  "not try to generate VP Intrinsics "
               << (UserIC > 1
                       ? "since interleave count specified is greater than 1.\n"
                       : "due to non-interleaving reasons.\n"));
  }

  /// Returns true if all loop blocks should be masked to fold tail loop.
  bool foldTailByMasking() const {
    return getTailFoldingStyle() != TailFoldingStyle::None;
  }

  void tryToEnablePartialAliasMasking() {
    assert(foldTailByMasking() && "Expected tail folding to be enabled!");
    assert(!foldTailWithEVL() &&
           "Did not expect to enable alias masking with EVL!");
    assert(PartialAliasMaskingStatus == AliasMaskingStatus::NotDecided);

    // Assume we fail to enable alias masking (in case we early exit).
    PartialAliasMaskingStatus = AliasMaskingStatus::Disabled;

    // Note: FixedOrderRecurrences are not supported yet as we cannot handle
    // the required `splice.right` with the alias-mask.
    if (!Opts.force_partial_aliasing_vectorization ||
        !Legal->getFixedOrderRecurrences().empty())
      return;

    const RuntimePointerChecking *Checks = Legal->getRuntimePointerChecking();
    if (!Checks)
      return;

    auto DiffChecks = Checks->getDiffChecks();
    if (!DiffChecks || DiffChecks->empty())
      return;

    [[maybe_unused]] auto HasPointerArgs = [](CallBase *CB) {
      return any_of(CB->args(), [](Value const *Arg) {
        return Arg->getType()->isPointerTy();
      });
    };

    for (BasicBlock *BB : TheLoop->blocks()) {
      for (Instruction &I : *BB) {
        if (!isa<LoadInst, StoreInst>(I)) {
          [[maybe_unused]] auto *Call = dyn_cast<CallInst>(&I);
          assert(
              (!I.mayReadOrWriteMemory() || (Call && !HasPointerArgs(Call))) &&
              "Skipped unexpected memory access");
          continue;
        }

        Type *ScalarTy = getLoadStoreType(&I);
        Value *Ptr = getLoadStorePointerOperand(&I);

        // Currently, we can't handle alias masking in reverse. Reversing the
        // alias mask is not correct (or necessary). When combined with
        // tail-folding the active lane mask should only be reversed where the
        // alias-mask is true.
        if (Legal->isConsecutivePtr(ScalarTy, Ptr) == -1)
          return;
      }
    }

    PartialAliasMaskingStatus = AliasMaskingStatus::Enabled;
  }

  bool usesEfficientByteCount() const { return UseEfficientByteCount; }

  /// Returns true if all loop blocks should have partial aliases masked.
  bool maskPartialAliasing() const {
    return PartialAliasMaskingStatus == AliasMaskingStatus::Enabled;
  }

  /// Returns true if the instructions in this block requires predication
  /// for any reason, e.g. because tail folding now requires a predicate,
  /// because memory accesses are masked due to an uncountable exit with side
  /// effects, or because the block in the original loop was predicated.
  bool blockNeedsPredicationForAnyReason(BasicBlock *BB) const {
    return foldTailByMasking() || Legal->hasUncountableExitWithSideEffects() ||
           Legal->blockNeedsPredication(BB);
  }

  /// Returns true if VP intrinsics with explicit vector length support should
  /// be generated in the tail folded loop.
  bool foldTailWithEVL() const {
    return getTailFoldingStyle() == TailFoldingStyle::DataWithEVL;
  }

  /// Returns true if the predicated reduction select should be used to set the
  /// incoming value for the reduction phi.
  bool usePredicatedReductionSelect(RecurKind RecurrenceKind,
                                    bool HasUsesOutsideReductionChain) const {
    // Force to use predicated reduction select since the EVL of the
    // second-to-last iteration might not be VF*UF.
    if (foldTailWithEVL())
      return true;

    // Force a predicated select with alias-masking to avoid propagating poison
    // values to the header phi for lanes outside the alias-mask.
    if (maskPartialAliasing())
      return true;

    // Note: For FindLast recurrences and multi-use reductions we prefer a
    // predicated select to simplify matching in handleFindLastReductions() and
    // handleMultiUseReductions() respectively, rather than handle multiple
    // cases.
    if (RecurrenceDescriptor::isFindLastRecurrenceKind(RecurrenceKind) ||
        HasUsesOutsideReductionChain)
      return true;

    return Opts.prefer_predicated_reduction_select ||
           TTI.preferPredicatedReductionSelect();
  }

  /// Estimate cost of an intrinsic call instruction CI if it were vectorized
  /// with factor VF.  Return the cost of the instruction, including
  /// scalarization overhead if it's needed.
  InstructionCost getVectorIntrinsicCost(CallInst *CI, ElementCount VF) const;

  /// Estimate cost of a call instruction CI if it were vectorized with factor
  /// VF. Return the cost of the instruction, including scalarization overhead
  /// if it's needed.
  InstructionCost getVectorCallCost(CallInst *CI, ElementCount VF) const;

  /// Invalidates decisions already taken by the cost model.
  void invalidateCostModelingDecisions() {
    WideningDecisions.clear();
    Uniforms.clear();
    Scalars.clear();
  }

  /// Returns the expected execution cost. The unit of the cost does
  /// not matter because we use the 'cost' units to compare different
  /// vector widths. The cost that is returned is *not* normalized by
  /// the factor width.
  InstructionCost expectedCost(ElementCount VF);

  /// Returns the execution time cost of an instruction for a given vector
  /// width. Vector width of one means scalar.
  InstructionCost getInstructionCost(Instruction *I, ElementCount VF);

  /// Returns true if \p Op should be considered invariant and if it is
  /// trivially hoistable.
  bool shouldConsiderInvariant(Value *Op);

  /// Returns true if \p I has been forced to be scalarized at \p VF.
  bool isForcedScalar(Instruction *I, ElementCount VF) const {
    auto FS = ForcedScalars.find(VF);
    return FS != ForcedScalars.end() && FS->second.contains(I);
  }

private:
  const VectorizeOptions &Opts;

  unsigned NumPredStores = 0;

  /// VF selection state independent of cost-modeling decisions.
  VFSelectionContext &Config;

  /// Wrapper around LoopVectorizationLegality::isUniform() that takes into
  /// account if alias-masking is enabled. We consider the VF to be unknown when
  /// alias masking.
  bool isUniform(Value *V, ElementCount VF) const {
    // With alias-masking our runtime VF is [2, VF] (and not necessarily a
    // power-of-two). Something that is uniform for VF may not be for the full
    // range.
    assert(PartialAliasMaskingStatus != AliasMaskingStatus::NotDecided &&
           "alias-mask status must be decided already");
    return Legal->isUniform(V, PartialAliasMaskingStatus ==
                                       AliasMaskingStatus::Disabled
                                   ? std::optional(VF)
                                   : std::nullopt);
  }

  /// Wrapper around LoopVectorizationLegality::isUniformMemOp() that takes into
  /// account if alias-masking is enabled. We consider the VF to be unknown when
  /// alias masking.
  bool isUniformMemOp(Instruction &I, ElementCount VF) const {
    assert(PartialAliasMaskingStatus != AliasMaskingStatus::NotDecided &&
           "alias-mask status must be decided already");
    return Legal->isUniformMemOp(I, PartialAliasMaskingStatus ==
                                            AliasMaskingStatus::Disabled
                                        ? std::optional(VF)
                                        : std::nullopt);
  }

  /// Calculate vectorization cost of memory instruction \p I.
  InstructionCost getMemoryInstructionCost(Instruction *I, ElementCount VF);

  /// The cost computation for scalarized memory instruction.
  InstructionCost getMemInstScalarizationCost(Instruction *I, ElementCount VF);

  /// The cost computation for interleaving group of memory instructions.
  InstructionCost getInterleaveGroupCost(Instruction *I, ElementCount VF) const;

  /// The cost computation for Gather/Scatter instruction.
  InstructionCost getGatherScatterCost(Instruction *I, ElementCount VF) const;

  /// The cost computation for widening instruction \p I with consecutive
  /// memory access.
  InstructionCost getConsecutiveMemOpCost(Instruction *I, ElementCount VF,
                                          InstWidening Kind);

  /// The cost calculation for Load/Store instruction \p I with uniform pointer -
  /// Load: scalar load + broadcast.
  /// Store: scalar store + (loop invariant value stored? 0 : extract of last
  /// element)
  InstructionCost getUniformMemOpCost(Instruction *I, ElementCount VF) const;

  /// Estimate the overhead of scalarizing an instruction. This is a
  /// convenience wrapper for the type-based getScalarizationOverhead API.
  InstructionCost getScalarizationOverhead(Instruction *I,
                                           ElementCount VF) const;

  /// A type representing the costs for instructions if they were to be
  /// scalarized rather than vectorized. The entries are Instruction-Cost
  /// pairs.
  using ScalarCostsTy = MapVector<Instruction *, InstructionCost>;

  /// A set containing all BasicBlocks that are known to present after
  /// vectorization as a predicated block.
  DenseMap<ElementCount, SmallPtrSet<BasicBlock *, 4>>
      PredicatedBBsAfterVectorization;

  /// Records whether it is allowed to have the original scalar loop execute at
  /// least once. This may be needed as a fallback loop in case runtime
  /// aliasing/dependence checks fail, or to handle the tail/remainder
  /// iterations when the trip count is unknown or doesn't divide by the VF,
  /// or as a peel-loop to handle gaps in interleave-groups.
  /// Under optsize and when the trip count is very small we don't allow any
  /// iterations to execute in the scalar loop.
  EpilogueLowering EpilogueLoweringStatus = CM_EpilogueAllowed;

  /// Control finally chosen tail folding style.
  TailFoldingStyle ChosenTailFoldingStyle = TailFoldingStyle::None;

  /// If partial alias masking is enabled/disabled or not decided.
  AliasMaskingStatus PartialAliasMaskingStatus = AliasMaskingStatus::NotDecided;

  /// The table lookup that must be eliminated to use the wider byte count VF.
  const LoadInst *WiderByteCountTableLoad = nullptr;

  /// Whether this target can reduce the byte predicates with a cheap popcount.
  bool UseEfficientByteCount = false;

  /// A map holding scalar costs for different vectorization factors. The
  /// presence of a cost for an instruction in the mapping indicates that the
  /// instruction will be scalarized when vectorizing with the associated
  /// vectorization factor. The entries are VF-ScalarCostTy pairs.
  DenseMap<ElementCount, ScalarCostsTy> InstsToScalarize;

  /// Holds the instructions known to be uniform after vectorization.
  /// The data is collected per VF.
  DenseMap<ElementCount, SmallPtrSet<Instruction *, 4>> Uniforms;

  /// Holds the instructions known to be scalar after vectorization.
  /// The data is collected per VF.
  DenseMap<ElementCount, SmallPtrSet<Instruction *, 4>> Scalars;

  /// Holds the instructions (address computations) that are forced to be
  /// scalarized.
  DenseMap<ElementCount, SmallSetVector<Instruction *, 4>> ForcedScalars;

  /// Returns the expected difference in cost from scalarizing the expression
  /// feeding a predicated instruction \p PredInst. The instructions to
  /// scalarize and their scalar costs are collected in \p ScalarCosts. A
  /// non-negative return value implies the expression will be scalarized.
  /// Currently, only single-use chains are considered for scalarization.
  InstructionCost computePredInstDiscount(Instruction *PredInst,
                                          ScalarCostsTy &ScalarCosts,
                                          ElementCount VF);

  /// Collect the instructions that are uniform after vectorization. An
  /// instruction is uniform if we represent it with a single scalar value in
  /// the vectorized loop corresponding to each vector iteration. Examples of
  /// uniform instructions include loop exit conditions and memory accesses to
  /// uniform addresses. Note that although uniformity implies an
  /// instruction will be scalar, the reverse is not true. In general, a
  /// scalarized instruction will be represented by VF scalar values in the
  /// vectorized loop, each corresponding to an iteration of the original
  /// scalar loop.
  void collectLoopUniforms(ElementCount VF);

  /// Collect the instructions that are scalar after vectorization. An
  /// instruction is scalar if it is known to be uniform or will be scalarized
  /// during vectorization. collectLoopScalars should only add non-uniform nodes
  /// to the list if they are used by a load/store instruction that is marked as
  /// CM_Scalarize. Non-uniform scalarized instructions will be represented by
  /// VF values in the vectorized loop, each corresponding to an iteration of
  /// the original scalar loop.
  void collectLoopScalars(ElementCount VF);

  /// Keeps cost model vectorization decision and cost for instructions.
  /// Right now it is used for memory instructions only.
  using DecisionList = DenseMap<std::pair<Instruction *, ElementCount>,
                                std::pair<InstWidening, InstructionCost>>;

  DecisionList WideningDecisions;

  /// Returns true if \p V is expected to be vectorized and it needs to be
  /// extracted.
  bool needsExtract(Value *V, ElementCount VF) const {
    Instruction *I = dyn_cast<Instruction>(V);
    if (VF.isScalar() || !I || !TheLoop->contains(I) ||
        TheLoop->isLoopInvariant(I) ||
        getWideningDecision(I, VF) == CM_Scalarize)
      return false;

    // Assume we can vectorize V (and hence we need extraction) if the
    // scalars are not computed yet. This can happen, because it is called
    // via getScalarizationOverhead from setCostBasedWideningDecision, before
    // the scalars are collected. That should be a safe assumption in most
    // cases, because we check if the operands have vectorizable types
    // beforehand in LoopVectorizationLegality.
    return !Scalars.contains(VF) || !isScalarAfterVectorization(I, VF);
  };

public:
  /// The loop that we evaluate.
  Loop *TheLoop;

  /// Predicated scalar evolution analysis.
  PredicatedScalarEvolution &PSE;

  /// Loop Info analysis.
  LoopInfo *LI;

  /// Vectorization legality.
  LoopVectorizationLegality *Legal;

  /// Vector target information.
  const TargetTransformInfo &TTI;

  /// Target Library Info.
  const TargetLibraryInfo *TLI;

  /// Assumption cache.
  AssumptionCache *AC;

  /// Interface to emit optimization remarks.
  OptimizationRemarkEmitter *ORE;

  /// A function to lazily fetch BlockFrequencyInfo. This avoids computing it
  /// unless necessary, e.g. when the loop isn't legal to vectorize or when
  /// there is no predication.
  std::function<BlockFrequencyInfo &()> GetBFI;
  /// The BlockFrequencyInfo returned from GetBFI.
  BlockFrequencyInfo *BFI = nullptr;
  /// Returns the BlockFrequencyInfo for the function if cached, otherwise
  /// fetches it via GetBFI. Avoids an indirect call to the std::function.
  BlockFrequencyInfo &getBFI() {
    if (!BFI)
      BFI = &GetBFI();
    return *BFI;
  }

  const Function *TheFunction;

  /// The interleave access information contains groups of interleaved accesses
  /// with the same stride and close to each other.
  InterleavedAccessInfo &InterleaveInfo;

  /// Values to ignore in the cost model.
  SmallPtrSet<const Value *, 16> ValuesToIgnore;

  /// Values to ignore in the cost model when VF > 1.
  SmallPtrSet<const Value *, 16> VecValuesToIgnore;
};
} // end namespace llvm

namespace {
/// Helper struct to manage generating runtime checks for vectorization.
///
/// The runtime checks are created up-front in temporary blocks to allow better
/// estimating the cost and un-linked from the existing IR. After deciding to
/// vectorize, the checks are attached to VPlan as IR or recipes. If deciding
/// not to vectorize, the temporary blocks are completely removed.
class GeneratedRTChecks {
  const VectorizeOptions &Opts;

  /// Basic block which contains the generated SCEV checks, if any.
  BasicBlock *SCEVCheckBlock = nullptr;

  /// The value representing the result of the generated SCEV checks. If it is
  /// nullptr no SCEV checks have been generated.
  Value *SCEVCheckCond = nullptr;

  /// Basic block which contains the generated memory runtime checks, if any.
  BasicBlock *MemCheckBlock = nullptr;

  /// The value representing the result of the generated memory runtime checks.
  /// If it is nullptr no memory runtime checks have been generated.
  Value *MemRuntimeCheckCond = nullptr;

  /// Whether checks were generated, retained after their IR is replaced or
  /// removed during VPlan execution.
  bool HasChecks = false;

  DominatorTree *DT;
  LoopInfo *LI;
  TargetTransformInfo *TTI;

  SCEVExpander SCEVExp;
  SCEVExpander MemCheckExp;

  bool CostTooHigh = false;

  Loop *OuterLoop = nullptr;

  PredicatedScalarEvolution &PSE;

  /// The kind of cost that we are calculating
  TTI::TargetCostKind CostKind;

  /// True if the loop is alias-masked (which allows us to omit diff checks).
  bool LoopUsesPartialAliasMasking = false;

public:
  GeneratedRTChecks(const VectorizeOptions &Opts,
                    PredicatedScalarEvolution &PSE, DominatorTree *DT,
                    LoopInfo *LI, TargetTransformInfo *TTI,
                    TTI::TargetCostKind CostKind,
                    bool LoopUsesPartialAliasMasking)
      : Opts(Opts), DT(DT), LI(LI), TTI(TTI),
        SCEVExp(*PSE.getSE(), "scev.check", /*PreserveLCSSA=*/false,
                /*SafeDivisorMode=*/true),
        MemCheckExp(*PSE.getSE(), "scev.check", /*PreserveLCSSA=*/false),
        PSE(PSE), CostKind(CostKind),
        LoopUsesPartialAliasMasking(LoopUsesPartialAliasMasking) {}

  /// Generate runtime checks in SCEVCheckBlock and MemCheckBlock, so we can
  /// accurately estimate the cost of the runtime checks. The blocks are
  /// un-linked from the IR and attached to VPlan as IR or recipes if
  /// profitable. Otherwise, the check blocks are removed completely. If \p LAI
  /// is nullptr (outer loops have no LoopAccessInfo), no memory runtime checks
  /// are generated.
  void create(Loop *L, const LoopAccessInfo *LAI,
              const SCEVPredicate &UnionPred, ElementCount VF, unsigned IC,
              OptimizationRemarkEmitter &ORE) {

    // Hard cutoff to limit compile-time increase in case a very large number of
    // runtime checks needs to be generated.
    // TODO: Skip cutoff if the loop is guaranteed to execute, e.g. due to
    // profile info.
    CostTooHigh = LAI && LAI->getNumRuntimePointerChecks() >
                             VectorizerParams::VectorizeMemoryCheckThreshold;
    if (CostTooHigh) {
      // Mark runtime checks as never succeeding when they exceed the threshold.
      MemRuntimeCheckCond = ConstantInt::getTrue(L->getHeader()->getContext());
      SCEVCheckCond = ConstantInt::getTrue(L->getHeader()->getContext());
      ORE.emit([&]() {
        return OptimizationRemarkAnalysisAliasing(
                   DEBUG_TYPE, "TooManyMemoryRuntimeChecks", L->getStartLoc(),
                   L->getHeader())
               << "loop not vectorized: too many memory checks needed";
      });
      LLVM_DEBUG(dbgs() << "LV: Too many memory checks needed.\n");
      return;
    }

    BasicBlock *LoopHeader = L->getHeader();
    BasicBlock *Preheader = L->getLoopPreheader();

    // Use SplitBlock to create blocks for SCEV & memory runtime checks to
    // ensure the blocks are properly added to LoopInfo & DominatorTree. Those
    // may be used by SCEVExpander. The blocks will be un-linked from their
    // predecessors and removed from LI & DT at the end of the function.
    if (!UnionPred.isAlwaysTrue()) {
      SCEVCheckBlock = SplitBlock(Preheader, Preheader->getTerminator(), DT, LI,
                                  nullptr, "vector.scevcheck");

      SCEVCheckCond = SCEVExp.expandCodeForPredicate(
          &UnionPred, SCEVCheckBlock->getTerminator(),
          /*NeedsFreeze=*/LAI &&
              LAI->getRuntimePointerChecking()->hasCompressedPtrs());
      if (isa<Constant>(SCEVCheckCond)) {
        // Clean up directly after expanding the predicate to a constant, to
        // avoid further expansions re-using anything left over from SCEVExp.
        SCEVExpanderCleaner SCEVCleaner(SCEVExp);
        SCEVCleaner.cleanup();
      }
    }

    // TODO: We need to estimate the cost of alias-masking in
    // GeneratedRTChecks::getCost(). We can't check the MemCheckBlock as the
    // alias-mask is generated later in VPlan.
    if (LAI && LAI->getRuntimePointerChecking()->Need &&
        !LoopUsesPartialAliasMasking) {
      const auto &RtPtrChecking = *LAI->getRuntimePointerChecking();
      auto *Pred = SCEVCheckBlock ? SCEVCheckBlock : Preheader;
      MemCheckBlock = SplitBlock(Pred, Pred->getTerminator(), DT, LI, nullptr,
                                 "vector.memcheck");

      auto DiffChecks = RtPtrChecking.getDiffChecks();
      if (DiffChecks) {
        MemRuntimeCheckCond = addDiffRuntimeChecks(
            MemCheckBlock->getTerminator(), *DiffChecks, MemCheckExp, VF, IC);
      } else {
        MemRuntimeCheckCond = addRuntimeChecks(
            MemCheckBlock->getTerminator(), L, RtPtrChecking.getChecks(),
            MemCheckExp, VectorizerParams::HoistRuntimeChecks);
      }
      assert(MemRuntimeCheckCond &&
             "no RT checks generated although RtPtrChecking "
             "claimed checks are required");
    }

    SCEVExp.eraseDeadInstructions(SCEVCheckCond);
    HasChecks = getSCEVChecks().first || getMemRuntimeChecks().first;

    if (!MemCheckBlock && !SCEVCheckBlock)
      return;

    // Unhook the temporary block with the checks, update various places
    // accordingly.
    if (SCEVCheckBlock)
      SCEVCheckBlock->replaceAllUsesWith(Preheader);
    if (MemCheckBlock)
      MemCheckBlock->replaceAllUsesWith(Preheader);

    if (SCEVCheckBlock) {
      SCEVCheckBlock->getTerminator()->moveBefore(
          Preheader->getTerminator()->getIterator());
      auto *UI = new UnreachableInst(Preheader->getContext(), SCEVCheckBlock);
      UI->setDebugLoc(DebugLoc::getTemporary());
      Preheader->getTerminator()->eraseFromParent();
    }
    if (MemCheckBlock) {
      MemCheckBlock->getTerminator()->moveBefore(
          Preheader->getTerminator()->getIterator());
      auto *UI = new UnreachableInst(Preheader->getContext(), MemCheckBlock);
      UI->setDebugLoc(DebugLoc::getTemporary());
      Preheader->getTerminator()->eraseFromParent();
    }

    DT->changeImmediateDominator(LoopHeader, Preheader);
    if (MemCheckBlock) {
      DT->eraseNode(MemCheckBlock);
      LI->removeBlock(MemCheckBlock);
    }
    if (SCEVCheckBlock) {
      DT->eraseNode(SCEVCheckBlock);
      LI->removeBlock(SCEVCheckBlock);
    }

    // Clean up directly if the memory checks folded to false, to avoid further
    // expansions re-using anything left over from MemCheckExp.
    if (MemCheckBlock && !getMemRuntimeChecks().first)
      eraseMemCheckBlock();

    // Outer loop is used as part of the later cost calculations.
    OuterLoop = L->getParentLoop();
  }

  InstructionCost getCost() {
    if (SCEVCheckBlock || MemCheckBlock)
      LLVM_DEBUG(dbgs() << "Calculating cost of runtime checks:\n");

    if (CostTooHigh) {
      InstructionCost Cost;
      Cost.setInvalid();
      LLVM_DEBUG(dbgs() << "  number of checks exceeded threshold\n");
      return Cost;
    }

    InstructionCost RTCheckCost = 0;
    if (SCEVCheckBlock)
      for (Instruction &I : *SCEVCheckBlock) {
        if (SCEVCheckBlock->getTerminator() == &I)
          continue;
        InstructionCost C = TTI->getInstructionCost(&I, CostKind);
        LLVM_DEBUG(dbgs() << "  " << C << "  for " << I << "\n");
        RTCheckCost += C;
      }
    if (MemCheckBlock) {
      InstructionCost MemCheckCost = 0;
      for (Instruction &I : *MemCheckBlock) {
        if (MemCheckBlock->getTerminator() == &I)
          continue;
        InstructionCost C = TTI->getInstructionCost(&I, CostKind);
        LLVM_DEBUG(dbgs() << "  " << C << "  for " << I << "\n");
        MemCheckCost += C;
      }

      // If the runtime memory checks are being created inside an outer loop
      // we should find out if these checks are outer loop invariant. If so,
      // the checks will likely be hoisted out and so the effective cost will
      // reduce according to the outer loop trip count.
      if (OuterLoop) {
        ScalarEvolution *SE = MemCheckExp.getSE();
        // TODO: If profitable, we could refine this further by analysing every
        // individual memory check, since there could be a mixture of loop
        // variant and invariant checks that mean the final condition is
        // variant.
        const SCEV *Cond = SE->getSCEV(MemRuntimeCheckCond);
        if (SE->isLoopInvariant(Cond, OuterLoop)) {
          // It seems reasonable to assume that we can reduce the effective
          // cost of the checks even when we know nothing about the trip
          // count. Assume that the outer loop executes at least twice.
          unsigned BestTripCount = 2;

          // Get the best known TC estimate.
          if (auto EstimatedTC = getSmallBestKnownTC(
                  Opts, PSE, OuterLoop, /* CanUseConstantMax = */ false))
            if (EstimatedTC->isFixed())
              BestTripCount = EstimatedTC->getFixedValue();

          InstructionCost NewMemCheckCost = MemCheckCost / BestTripCount;

          // Let's ensure the cost is always at least 1.
          NewMemCheckCost = std::max(NewMemCheckCost, InstructionCost(1));

          if (BestTripCount > 1)
            LLVM_DEBUG(dbgs()
                       << "We expect runtime memory checks to be hoisted "
                       << "out of the outer loop. Cost reduced from "
                       << MemCheckCost << " to " << NewMemCheckCost << '\n');

          MemCheckCost = NewMemCheckCost;
        }
      }

      RTCheckCost += MemCheckCost;
    }

    if (SCEVCheckBlock || MemCheckBlock)
      LLVM_DEBUG(dbgs() << "Total cost of runtime checks: " << RTCheckCost
                        << "\n");

    return RTCheckCost;
  }

  /// Remove the created SCEV & memory runtime check blocks & instructions, if
  /// unused.
  ~GeneratedRTChecks() {
    SCEVExpanderCleaner SCEVCleaner(SCEVExp);
    bool SCEVChecksUsed = !SCEVCheckBlock || !pred_empty(SCEVCheckBlock);
    if (SCEVChecksUsed)
      SCEVCleaner.markResultUsed();

    if (MemCheckBlock && pred_empty(MemCheckBlock))
      eraseMemCheckBlock();

    SCEVCleaner.cleanup();

    if (!SCEVChecksUsed)
      SCEVCheckBlock->eraseFromParent();
  }

  /// Retrieves the SCEVCheckCond and SCEVCheckBlock that were generated as IR
  /// outside VPlan.
  std::pair<Value *, BasicBlock *> getSCEVChecks() const {
    using namespace llvm::PatternMatch;
    if (!SCEVCheckCond || match(SCEVCheckCond, m_ZeroInt()))
      return {nullptr, nullptr};

    return {SCEVCheckCond, SCEVCheckBlock};
  }

  /// Retrieves the MemCheckCond and MemCheckBlock that were generated as IR
  /// outside VPlan.
  std::pair<Value *, BasicBlock *> getMemRuntimeChecks() const {
    using namespace llvm::PatternMatch;
    if (MemRuntimeCheckCond && match(MemRuntimeCheckCond, m_ZeroInt()))
      return {nullptr, nullptr};
    return {MemRuntimeCheckCond, MemCheckBlock};
  }

  /// Return true if any runtime checks have been added
  bool hasChecks() const { return HasChecks; }

  /// Erase the memory check block, its instructions and their SCEV expansions.
  void eraseMemCheckBlock() {
    SCEVExpanderCleaner MemCheckCleaner(MemCheckExp);
    auto &SE = *MemCheckExp.getSE();
    // Memory runtime check generation creates compares that use expanded
    // values. Remove them before running the SCEVExpanderCleaner.
    for (auto &I : make_early_inc_range(reverse(*MemCheckBlock))) {
      if (MemCheckExp.isInsertedInstruction(&I))
        continue;
      SE.forgetValue(&I);
      I.eraseFromParent();
    }
    MemCheckCleaner.cleanup();
    MemCheckBlock->eraseFromParent();
    MemCheckBlock = nullptr;
    MemRuntimeCheckCond = nullptr;
  }
};
} // namespace

static bool useActiveLaneMask(TailFoldingStyle Style) {
  return Style == TailFoldingStyle::Data ||
         Style == TailFoldingStyle::DataAndControlFlow;
}

static bool useActiveLaneMaskForControlFlow(TailFoldingStyle Style) {
  return Style == TailFoldingStyle::DataAndControlFlow;
}

// Return true if \p OuterLp is an outer loop annotated with hints for explicit
// vectorization. The loop needs to be annotated with #pragma omp simd
// simdlen(#) or #pragma clang vectorize(enable) vectorize_width(#). If the
// vector length information is not provided, vectorization is not considered
// explicit. Interleave hints are not allowed either. These limitations will be
// relaxed in the future.
// Please, note that we are currently forced to abuse the pragma 'clang
// vectorize' semantics. This pragma provides *auto-vectorization hints*
// (i.e., LV must check that vectorization is legal) whereas pragma 'omp simd'
// provides *explicit vectorization hints* (LV can bypass legal checks and
// assume that vectorization is legal). However, both hints are implemented
// using the same metadata (llvm.loop.vectorize, processed by
// LoopVectorizeHints). This will be fixed in the future when the native IR
// representation for pragma 'omp simd' is introduced.
static bool isExplicitVecOuterLoop(const VectorizeOptions &Opts, Loop *OuterLp,
                                   OptimizationRemarkEmitter *ORE) {
  assert(!OuterLp->isInnermost() && "This is not an outer loop");
  LoopVectorizeHints Hints(Opts, OuterLp, true /*DisableInterleaving*/, *ORE);

  // Only outer loops with an explicit vectorization hint are supported.
  // Unannotated outer loops are ignored.
  if (Hints.getForce() == LoopVectorizeHints::FK_Undefined)
    return false;

  if (!Hints.allowVectorization(OuterLp, true /*VectorizeOnlyWhenForced*/)) {
    LLVM_DEBUG(dbgs() << "LV: Loop hints prevent outer loop vectorization.\n");
    return false;
  }

  if (Hints.getInterleave() > 1) {
    // TODO: Interleave support is future work.
    LLVM_DEBUG(dbgs() << "LV: Not vectorizing: Interleave is not supported for "
                         "outer loops.\n");
    Hints.emitRemarkWithHints();
    return false;
  }

  return true;
}

static void collectSupportedLoops(const VectorizeOptions &Opts, Loop &L,
                                  LoopInfo *LI, OptimizationRemarkEmitter *ORE,
                                  SmallVectorImpl<Loop *> &V) {
  // Collect inner loops and outer loops without irreducible control flow. For
  // now, only collect outer loops that have explicit vectorization hints. If we
  // are stress testing the VPlan H-CFG construction, we collect the outermost
  // loop of every loop nest.
  if (L.isInnermost() || Opts.vplan_build_outerloop_stress_test ||
      (Opts.enable_vplan_native_path &&
       isExplicitVecOuterLoop(Opts, &L, ORE))) {
    LoopBlocksRPO RPOT(&L);
    RPOT.perform(LI);
    if (!containsIrreducibleCFG<const BasicBlock *>(RPOT, *LI)) {
      V.push_back(&L);
      // TODO: Collect inner loops inside marked outer loops in case
      // vectorization fails for the outer loop. Do not invoke
      // 'containsIrreducibleCFG' again for inner loops when the outer loop is
      // already known to be reducible. We can use an inherited attribute for
      // that.
      return;
    }
  }
  for (Loop *InnerL : L)
    collectSupportedLoops(Opts, *InnerL, LI, ORE, V);
}

//===----------------------------------------------------------------------===//
// Implementation of LoopVectorizationCostModel and LoopVectorizationPlanner.
//===----------------------------------------------------------------------===//

/// For the given VF and UF and maximum trip count computed for the loop, return
/// whether the induction variable might overflow in the vectorized loop. If not,
/// then we know a runtime overflow check always evaluates to false and can be
/// removed.
static bool
isIndvarOverflowCheckKnownFalse(const VectorizeOptions &Opts,
                                const LoopVectorizationCostModel *Cost,
                                ElementCount VF) {
  // The exact unroll factor is not known yet, so be conservative.
  uint64_t MaxUF = std::max(Cost->TTI.getMaxInterleaveFactor(VF, false),
                            Cost->TTI.getMaxInterleaveFactor(VF, true));

  IntegerType *IdxTy = Cost->Legal->getWidestInductionType();
  APInt MaxUIntTripCount = IdxTy->getMask();

  // We know the runtime overflow check is known false iff the (max) trip-count
  // is known and (max) trip-count + (VF * UF) does not overflow in the type of
  // the vector loop induction variable.
  if (std::optional<ElementCount> TC = getSmallBestKnownTC(
          Opts, Cost->PSE, Cost->TheLoop,
          /*CanUseConstantMax=*/true, /*CanExcludeZeroTrips=*/false,
          /*ComputeUpperBoundOnly=*/true)) {
    // Compute the maximum runtime values of VF and the trip count.
    std::optional<uint64_t> MaxStep =
        getMaxRuntimeElementCount(VF * MaxUF, *Cost->TheFunction);
    std::optional<uint64_t> MaxTC =
        getMaxRuntimeElementCount(*TC, *Cost->TheFunction);
    if (!MaxStep || !MaxTC)
      return false;

    // Bail out if the maximum trip count is not representable in the induction
    // variable's type.
    if (MaxUIntTripCount.ult(*MaxTC))
      return false;

    return (MaxUIntTripCount - *MaxTC).ugt(*MaxStep);
  }

  return false;
}

// Return whether we allow using masked interleave-groups (for dealing with
// strided loads/stores that reside in predicated blocks, or for dealing
// with gaps).
static bool useMaskedInterleavedAccesses(const VectorizeOptions &Opts,
                                         const TargetTransformInfo &TTI) {
  // If an override option has been passed in for interleaved accesses, use it.
  return valueOr(Opts.enable_masked_interleaved_mem_accesses,
                 TTI.enableMaskedInterleavedAccessVectorization());
}

/// Replace \p VPBB with a VPIRBasicBlock wrapping \p IRBB. All recipes from \p
/// VPBB are moved to the end of the newly created VPIRBasicBlock. All
/// predecessors and successors of VPBB, if any, are rewired to the new
/// VPIRBasicBlock. If \p VPBB may be unreachable, \p Plan must be passed.
static VPIRBasicBlock *replaceVPBBWithIRVPBB(VPBasicBlock *VPBB,
                                             BasicBlock *IRBB,
                                             VPlan *Plan = nullptr) {
  if (!Plan)
    Plan = VPBB->getPlan();
  VPIRBasicBlock *IRVPBB = Plan->createEmptyVPIRBasicBlock(IRBB);
  auto IP = IRVPBB->begin();
  for (auto &R : make_early_inc_range(VPBB->phis()))
    R.moveBefore(IP);

  for (auto &R :
       make_early_inc_range(make_range(VPBB->getFirstNonPhi(), VPBB->end())))
    R.moveBefore(IRVPBB->end());

  VPBlockUtils::reassociateBlocks(VPBB, IRVPBB);
  // VPBB is now dead and will be cleaned up when the plan gets destroyed.
  return IRVPBB;
}

/// Knowing that loop \p L executes a single vector iteration, add instructions
/// that will get simplified and thus should not have any cost to \p
/// InstsToIgnore.
static void addFullyUnrolledInstructionsToIgnore(
    Loop *L, const LoopVectorizationLegality::InductionList &IL,
    SmallPtrSetImpl<Instruction *> &InstsToIgnore) {
  auto *Cmp = L->getLatchCmpInst();
  if (Cmp)
    InstsToIgnore.insert(Cmp);
  for (PHINode *IV : IL.keys()) {
    // The induction is free: a widened induction generates a vector phi with
    // its start value and an increment that is dead without a backedge.
    InstsToIgnore.insert(IV);

    // Get next iteration value of the induction variable.
    Instruction *IVInst =
        cast<Instruction>(IV->getIncomingValueForBlock(L->getLoopLatch()));
    if (all_of(IVInst->users(),
               [&](const User *U) { return U == IV || U == Cmp; }))
      InstsToIgnore.insert(IVInst);
  }
}

namespace {

struct CSEDenseMapInfo {
  static bool canHandle(const Instruction *I) {
    return isa<InsertElementInst>(I) || isa<ExtractElementInst>(I) ||
           isa<ShuffleVectorInst>(I) || isa<GetElementPtrInst>(I);
  }

  static unsigned getHashValue(const Instruction *I) {
    assert(canHandle(I) && "Unknown instruction!");
    return hash_combine(I->getOpcode(),
                        hash_combine_range(I->operand_values()));
  }

  static bool isEqual(const Instruction *LHS, const Instruction *RHS) {
    return LHS->isIdenticalTo(RHS);
  }
};

} // end anonymous namespace

/// FIXME: This legacy common-subexpression-elimination routine is scheduled for
/// removal, in favor of the VPlan-based one.
static void legacyCSE(BasicBlock *BB) {
  // Perform simple cse.
  SmallDenseMap<Instruction *, Instruction *, 4, CSEDenseMapInfo> CSEMap;
  for (Instruction &In : llvm::make_early_inc_range(*BB)) {
    if (!CSEDenseMapInfo::canHandle(&In))
      continue;

    // Check if we can replace this instruction with any of the
    // visited instructions.
    if (Instruction *V = CSEMap.lookup(&In)) {
      In.replaceAllUsesWith(V);
      In.eraseFromParent();
      continue;
    }

    CSEMap[&In] = &In;
  }
}

/// This function attempts to return a value that represents the ElementCount
/// at runtime. For fixed-width VFs we know this precisely at compile
/// time, but for scalable VFs we calculate it based on an estimate of the
/// vscale value.
static unsigned estimateElementCount(ElementCount VF,
                                     std::optional<unsigned> VScale) {
  unsigned EstimatedVF = VF.getKnownMinValue();
  if (VF.isScalable())
    if (VScale)
      EstimatedVF *= *VScale;
  assert(EstimatedVF >= 1 && "Estimated VF shouldn't be less than 1");
  return EstimatedVF;
}

/// Returns the vector library variant function of \p CI usable at \p VF,
/// respecting \p MaskRequired, or nullptr if none is found: a mapping with
/// matching VF, masked if required, whose vector function is declared in the
/// module.
static Function *getVectorLibraryVariantFor(const CallInst &CI, ElementCount VF,
                                            bool MaskRequired,
                                            const TargetLibraryInfo *TLI) {
  if (!TLI || CI.isNoBuiltin())
    return nullptr;
  for (const VFInfo &Info : VFDatabase::getMappings(CI))
    if (Info.Shape.VF == VF && (!MaskRequired || Info.isMasked()))
      if (Function *F = CI.getModule()->getFunction(Info.VectorName))
        return F;
  return nullptr;
}

/// Returns true iff \p CI has a library vector variant usable at \p VF.
static bool hasVectorLibraryVariantFor(const CallInst &CI, ElementCount VF,
                                       bool MaskRequired,
                                       const TargetLibraryInfo *TLI) {
  return getVectorLibraryVariantFor(CI, VF, MaskRequired, TLI) != nullptr;
}

InstructionCost
LoopVectorizationCostModel::getVectorCallCost(CallInst *CI,
                                              ElementCount VF) const {
  Type *RetTy = CI->getType();
  SmallVector<Type *, 4> Tys;
  for (auto &ArgOp : CI->args())
    Tys.push_back(ArgOp->getType());

  InstructionCost ScalarCallCost = TTI.getCallInstrCost(
      CI->getCalledFunction(), RetTy, Tys, Config.CostKind);

  // Cost of the scalar call (scalar VF) or its scalarization (vector VF). The
  // scalarization cost is only meaningful for fixed VFs.
  InstructionCost Cost = VF.isScalable()
                             ? InstructionCost::getInvalid()
                             : ScalarCallCost * VF.getKnownMinValue() +
                                   getScalarizationOverhead(CI, VF);

  // The call may be vectorized at this VF, via a vector intrinsic or a vector
  // library variant.
  if (getVectorIntrinsicIDForCall(CI, TLI))
    Cost = std::min(Cost, getVectorIntrinsicCost(CI, VF));

  if (Function *Variant =
          getVectorLibraryVariantFor(*CI, VF, isMaskRequired(CI), TLI))
    Cost = std::min(Cost,
                    TTI.getCallInstrCost(
                        /*F=*/nullptr, Variant->getReturnType(),
                        Variant->getFunctionType()->params(), Config.CostKind));

  return Cost;
}

static Type *maybeVectorizeType(Type *Ty, ElementCount VF) {
  if (VF.isScalar() || !canVectorizeTy(Ty))
    return Ty;
  return toVectorizedTy(Ty, VF);
}

InstructionCost
LoopVectorizationCostModel::getVectorIntrinsicCost(CallInst *CI,
                                                   ElementCount VF) const {
  Intrinsic::ID ID = getVectorIntrinsicIDForCall(CI, TLI);
  assert(ID && "Expected intrinsic call!");
  Type *RetTy = maybeVectorizeType(CI->getType(), VF);
  FastMathFlags FMF;
  if (auto *FPMO = dyn_cast<FPMathOperator>(CI))
    FMF = FPMO->getFastMathFlags();

  SmallVector<const Value *> Arguments(CI->args());
  FunctionType *FTy = CI->getCalledFunction()->getFunctionType();
  SmallVector<Type *> ParamTys;
  std::transform(FTy->param_begin(), FTy->param_end(),
                 std::back_inserter(ParamTys),
                 [&](Type *Ty) { return maybeVectorizeType(Ty, VF); });

  IntrinsicCostAttributes CostAttrs(ID, RetTy, Arguments, ParamTys, FMF,
                                    dyn_cast<IntrinsicInst>(CI),
                                    InstructionCost::getInvalid());
  return TTI.getIntrinsicInstrCost(CostAttrs, Config.CostKind);
}

void LoopVectorizationCostModel::collectLoopScalars(ElementCount VF) {
  // We should not collect Scalars more than once per VF. Right now, this
  // function is called from collectUniformsAndScalars(), which already does
  // this check. Collecting Scalars for VF=1 does not make any sense.
  assert(VF.isVector() && !Scalars.contains(VF) &&
         "This function should not be visited twice for the same VF");

  // This avoids any chances of creating a REPLICATE recipe during planning
  // since that would result in generation of scalarized code during execution,
  // which is not supported for scalable vectors.
  if (VF.isScalable()) {
    Scalars[VF].insert_range(Uniforms[VF]);
    return;
  }

  SmallSetVector<Instruction *, 8> Worklist;

  // These sets are used to seed the analysis with pointers used by memory
  // accesses that will remain scalar.
  SmallSetVector<Instruction *, 8> ScalarPtrs;
  SmallPtrSet<Instruction *, 8> PossibleNonScalarPtrs;
  auto *Latch = TheLoop->getLoopLatch();

  // A helper that returns true if the use of Ptr by MemAccess will be scalar.
  // The pointer operands of loads and stores will be scalar as long as the
  // memory access is not a gather/scatter or histogram operation. The value
  // operand of a store will remain scalar if the store is scalarized.
  auto IsScalarUse = [&](Instruction *MemAccess, Value *Ptr) {
    InstWidening WideningDecision = getWideningDecision(MemAccess, VF);
    assert(WideningDecision != CM_Unknown &&
           "Widening decision should be ready at this moment");
    auto *Store = dyn_cast<StoreInst>(MemAccess);
    if (Store && Ptr == Store->getValueOperand())
      return WideningDecision == CM_Scalarize;
    assert(Ptr == getLoadStorePointerOperand(MemAccess) &&
           "Ptr is neither a value or pointer operand");
    return WideningDecision != CM_GatherScatter &&
           !(Store && Legal->getHistogramInfo(Store));
  };

  // A helper that returns true if the given value is a getelementptr
  // instruction contained in the loop.
  auto IsLoopVaryingGEP = [&](Value *V) {
    return isa<GetElementPtrInst>(V) && !TheLoop->isLoopInvariant(V);
  };

  // A helper that evaluates a memory access's use of a pointer. If the use will
  // be a scalar use and the pointer is only used by memory accesses, we place
  // the pointer in ScalarPtrs. Otherwise, the pointer is placed in
  // PossibleNonScalarPtrs.
  auto EvaluatePtrUse = [&](Instruction *MemAccess, Value *Ptr) {
    // We only care about bitcast and getelementptr instructions contained in
    // the loop.
    if (!IsLoopVaryingGEP(Ptr))
      return;

    // If the pointer has already been identified as scalar (e.g., if it was
    // also identified as uniform), there's nothing to do.
    auto *I = cast<Instruction>(Ptr);
    if (Worklist.count(I))
      return;

    // If the use of the pointer will be a scalar use, and all users of the
    // pointer are memory accesses, place the pointer in ScalarPtrs. Otherwise,
    // place the pointer in PossibleNonScalarPtrs.
    if (IsScalarUse(MemAccess, Ptr) &&
        all_of(I->users(), IsaPred<LoadInst, StoreInst>))
      ScalarPtrs.insert(I);
    else
      PossibleNonScalarPtrs.insert(I);
  };

  // We seed the scalars analysis with three classes of instructions: (1)
  // instructions marked uniform-after-vectorization and (2) bitcast,
  // getelementptr and (pointer) phi instructions used by memory accesses
  // requiring a scalar use.
  //
  // (1) Add to the worklist all instructions that have been identified as
  // uniform-after-vectorization.
  Worklist.insert_range(Uniforms[VF]);

  // (2) Add to the worklist all bitcast and getelementptr instructions used by
  // memory accesses requiring a scalar use. The pointer operands of loads and
  // stores will be scalar unless the operation is a gather or scatter.
  // The value operand of a store will remain scalar if the store is scalarized.
  for (auto *BB : TheLoop->blocks())
    for (auto &I : *BB) {
      if (auto *Load = dyn_cast<LoadInst>(&I)) {
        EvaluatePtrUse(Load, Load->getPointerOperand());
      } else if (auto *Store = dyn_cast<StoreInst>(&I)) {
        EvaluatePtrUse(Store, Store->getPointerOperand());
        EvaluatePtrUse(Store, Store->getValueOperand());
      }
    }
  for (auto *I : ScalarPtrs)
    if (!PossibleNonScalarPtrs.count(I)) {
      LLVM_DEBUG(dbgs() << "LV: Found scalar instruction: " << *I << "\n");
      Worklist.insert(I);
    }

  // Insert the forced scalars.
  // FIXME: Currently VPWidenPHIRecipe() often creates a dead vector
  // induction variable when the PHI user is scalarized.
  auto ForcedScalar = ForcedScalars.find(VF);
  if (ForcedScalar != ForcedScalars.end())
    for (auto *I : ForcedScalar->second) {
      LLVM_DEBUG(dbgs() << "LV: Found (forced) scalar instruction: " << *I << "\n");
      Worklist.insert(I);
    }

  // Expand the worklist by looking through any bitcasts and getelementptr
  // instructions we've already identified as scalar. This is similar to the
  // expansion step in collectLoopUniforms(); however, here we're only
  // expanding to include additional bitcasts and getelementptr instructions.
  unsigned Idx = 0;
  while (Idx != Worklist.size()) {
    Instruction *Dst = Worklist[Idx++];
    if (!IsLoopVaryingGEP(Dst->getOperand(0)))
      continue;
    auto *Src = cast<Instruction>(Dst->getOperand(0));
    if (llvm::all_of(Src->users(), [&](User *U) -> bool {
          auto *J = cast<Instruction>(U);
          return !TheLoop->contains(J) || Worklist.count(J) ||
                 ((isa<LoadInst>(J) || isa<StoreInst>(J)) &&
                  IsScalarUse(J, Src));
        })) {
      Worklist.insert(Src);
      LLVM_DEBUG(dbgs() << "LV: Found scalar instruction: " << *Src << "\n");
    }
  }

  // An induction variable will remain scalar if all users of the induction
  // variable and induction variable update remain scalar.
  for (const auto &Induction : Legal->getInductionVars()) {
    auto *Ind = Induction.first;
    auto *IndUpdate = cast<Instruction>(Ind->getIncomingValueForBlock(Latch));

    // If tail-folding is applied, the primary induction variable will be used
    // to feed a vector compare.
    if (Ind == Legal->getPrimaryInduction() && foldTailByMasking())
      continue;

    // Returns true if \p Indvar is a pointer induction that is used directly by
    // load/store instruction \p I.
    auto IsDirectLoadStoreFromPtrIndvar = [&](Instruction *Indvar,
                                              Instruction *I) {
      return Induction.second.getKind() ==
                 InductionDescriptor::IK_PtrInduction &&
             (isa<LoadInst>(I) || isa<StoreInst>(I)) &&
             Indvar == getLoadStorePointerOperand(I) && IsScalarUse(I, Indvar);
    };

    // Determine if all users of the induction variable are scalar after
    // vectorization.
    bool ScalarInd = all_of(Ind->users(), [&](User *U) -> bool {
      auto *I = cast<Instruction>(U);
      return I == IndUpdate || !TheLoop->contains(I) || Worklist.count(I) ||
             IsDirectLoadStoreFromPtrIndvar(Ind, I);
    });
    if (!ScalarInd)
      continue;

    // If the induction variable update is a fixed-order recurrence, neither the
    // induction variable or its update should be marked scalar after
    // vectorization.
    auto *IndUpdatePhi = dyn_cast<PHINode>(IndUpdate);
    if (IndUpdatePhi && Legal->isFixedOrderRecurrence(IndUpdatePhi))
      continue;

    // Determine if all users of the induction variable update instruction are
    // scalar after vectorization.
    bool ScalarIndUpdate = all_of(IndUpdate->users(), [&](User *U) -> bool {
      auto *I = cast<Instruction>(U);
      return I == Ind || !TheLoop->contains(I) || Worklist.count(I) ||
             IsDirectLoadStoreFromPtrIndvar(IndUpdate, I);
    });
    if (!ScalarIndUpdate)
      continue;

    // The induction variable and its update instruction will remain scalar.
    Worklist.insert(Ind);
    Worklist.insert(IndUpdate);
    LLVM_DEBUG(dbgs() << "LV: Found scalar instruction: " << *Ind << "\n");
    LLVM_DEBUG(dbgs() << "LV: Found scalar instruction: " << *IndUpdate
                      << "\n");
  }

  Scalars[VF].insert_range(Worklist);
}

bool LoopVectorizationCostModel::isLegalMaskedLoadOrStore(
    Instruction *I, ElementCount VF) const {
  assert(isa<LoadInst>(I) || isa<StoreInst>(I));
  return Config.isLegalMaskedLoadOrStore(isa<LoadInst>(I), getLoadStoreType(I),
                                         getLoadStoreAlignment(I),
                                         getLoadStoreAddressSpace(I));
}

bool LoopVectorizationCostModel::isLegalGatherOrScatter(Instruction *I,
                                                        ElementCount VF) const {
  assert((isa<LoadInst, StoreInst>(I)));
  return Config.isLegalGatherOrScatter(isa<LoadInst>(I), getLoadStoreType(I),
                                       getLoadStoreAlignment(I), VF);
}

bool LoopVectorizationCostModel::isScalarWithPredication(Instruction *I,
                                                         ElementCount VF) {
  if (!isPredicatedInst(I))
    return false;

  // Do we have a non-scalar lowering for this predicated
  // instruction? No - it is scalar with predication.
  switch(I->getOpcode()) {
  default:
    return true;
  case Instruction::Call: {
    if (VF.isScalar())
      return true;
    auto *CI = cast<CallInst>(I);
    // A vector intrinsic or library variant lowering avoids scalarization.
    return !getVectorIntrinsicIDForCall(CI, TLI) &&
           !hasVectorLibraryVariantFor(*CI, VF, isMaskRequired(CI), TLI);
  }
  case Instruction::Load:
  case Instruction::Store: {
    Type *ScalarTy = getLoadStoreType(I);
    Value *Ptr = getLoadStorePointerOperand(I);
    if (Legal->isCompressedLoadOrStore(I))
      return false; // We can't scalarize compressed loads/stores.
    bool IsConsecutive = Legal->isConsecutivePtr(ScalarTy, Ptr);
    return !(IsConsecutive && isLegalMaskedLoadOrStore(I, VF)) &&
           !isLegalGatherOrScatter(I, VF);
  }
  case Instruction::UDiv:
  case Instruction::SDiv:
  case Instruction::SRem:
  case Instruction::URem: {
    // We have the option to use the llvm.masked.udiv intrinsics to avoid
    // predication. The cost based decision here will always select the masked
    // intrinsics for scalable vectors as scalarization isn't legal.
    const auto [ScalarCost, MaskedCost] = getDivRemSpeculationCost(I, VF);
    return isDivRemScalarWithPredication(ScalarCost, MaskedCost);
  }
  }
}

bool LoopVectorizationCostModel::isMaskRequired(Instruction *I) const {
  return Legal->isMaskRequired(I, foldTailByMasking());
}

// TODO: Fold into LoopVectorizationLegality::isMaskRequired.
bool LoopVectorizationCostModel::isPredicatedInst(Instruction *I) const {
  // TODO: We can use the loop-preheader as context point here and get
  // context sensitive reasoning for isSafeToSpeculativelyExecute.
  if (isSafeToSpeculativelyExecute(I) ||
      (isa<LoadInst, StoreInst, CallInst>(I) && !isMaskRequired(I)) ||
      isa<UncondBrInst, CondBrInst, SwitchInst, PHINode, AllocaInst>(I))
    return false;

  // If the instruction was executed conditionally in the original scalar loop,
  // predication is needed with a mask whose lanes are all possibly inactive.
  if (Legal->blockNeedsPredication(I->getParent()))
    return true;

  // If we're not folding the tail by masking and not vectorizing a loop with
  // uncountable exits and side effects, predication is unnecessary.
  if (!foldTailByMasking() && !Legal->hasUncountableExitWithSideEffects())
    return false;

  // All that remain are instructions with side-effects originally executed in
  // the loop unconditionally, but now execute under a tail-fold mask (only)
  // having at least one active lane (the first). If the side-effects of the
  // instruction are invariant, executing it w/o (the tail-folding) mask is safe
  // - it will cause the same side-effects as when masked.
  switch(I->getOpcode()) {
  default:
    llvm_unreachable(
        "instruction should have been considered by earlier checks");
  case Instruction::Call:
    // Side-effects of a Call are assumed to be non-invariant, needing a
    // (fold-tail) mask.
    assert(isMaskRequired(I) &&
           "should have returned earlier for calls not needing a mask");
    return true;
  case Instruction::Load:
    // If the address is loop invariant no predication is needed.
    return !Legal->isInvariant(getLoadStorePointerOperand(I));
  case Instruction::Store: {
    // For stores, we need to prove both speculation safety (which follows from
    // the same argument as loads), but also must prove the value being stored
    // is correct.  The easiest form of the later is to require that all values
    // stored are the same.
    return !(Legal->isInvariant(getLoadStorePointerOperand(I)) &&
             TheLoop->isLoopInvariant(cast<StoreInst>(I)->getValueOperand()));
  }
  case Instruction::UDiv:
  case Instruction::URem:
    // If the divisor is loop-invariant no predication is needed.
    return !Legal->isInvariant(I->getOperand(1));
  case Instruction::SDiv:
  case Instruction::SRem:
    // Conservative for now, since masked-off lanes may be poison and could
    // trigger signed overflow.
    return true;
  }
}

uint64_t LoopVectorizationCostModel::getPredBlockCostDivisor(
    TargetTransformInfo::TargetCostKind CostKind, const BasicBlock *BB) {
  if (CostKind == TTI::TCK_CodeSize)
    return 1;
  // If the block wasn't originally predicated then return early to avoid
  // computing BlockFrequencyInfo unnecessarily.
  if (!Legal->blockNeedsPredication(BB))
    return 1;

  uint64_t HeaderFreq =
      getBFI().getBlockFreq(TheLoop->getHeader()).getFrequency();
  uint64_t BBFreq = getBFI().getBlockFreq(BB).getFrequency();
  assert(HeaderFreq >= BBFreq &&
         "Header has smaller block freq than dominated BB?");
  return std::round((double)HeaderFreq / BBFreq);
}

static Intrinsic::ID getMaskedDivRemIntrinsic(unsigned Opcode) {
  switch (Opcode) {
  case Instruction::UDiv:
    return Intrinsic::masked_udiv;
  case Instruction::SDiv:
    return Intrinsic::masked_sdiv;
  case Instruction::URem:
    return Intrinsic::masked_urem;
  case Instruction::SRem:
    return Intrinsic::masked_srem;
  default:
    llvm_unreachable("Unexpected opcode");
  }
}

std::pair<InstructionCost, InstructionCost>
LoopVectorizationCostModel::getDivRemSpeculationCost(Instruction *I,
                                                     ElementCount VF) {
  assert(I->getOpcode() == Instruction::UDiv ||
         I->getOpcode() == Instruction::SDiv ||
         I->getOpcode() == Instruction::SRem ||
         I->getOpcode() == Instruction::URem);
  assert(!isSafeToSpeculativelyExecute(I));

  // Scalarization isn't legal for scalable vector types
  InstructionCost ScalarizationCost = InstructionCost::getInvalid();
  if (!VF.isScalable()) {
    // Get the scalarization cost and scale this amount by the probability of
    // executing the predicated block. If the instruction is not predicated,
    // we fall through to the next case.
    ScalarizationCost = 0;

    // These instructions have a non-void type, so account for the phi nodes
    // that we will create. This cost is likely to be zero. The phi node
    // cost, if any, should be scaled by the block probability because it
    // models a copy at the end of each predicated block.
    ScalarizationCost += VF.getFixedValue() *
                         TTI.getCFInstrCost(Instruction::PHI, Config.CostKind);

    // The cost of the non-predicated instruction.
    ScalarizationCost +=
        VF.getFixedValue() * TTI.getArithmeticInstrCost(
                                 I->getOpcode(), I->getType(), Config.CostKind);

    // The cost of insertelement and extractelement instructions needed for
    // scalarization.
    ScalarizationCost += getScalarizationOverhead(I, VF);

    // Scale the cost by the probability of executing the predicated blocks.
    // This assumes the predicated block for each vector lane is equally
    // likely.
    ScalarizationCost =
        ScalarizationCost /
        getPredBlockCostDivisor(Config.CostKind, I->getParent());
  }

  auto *VecTy = toVectorTy(I->getType(), VF);
  auto *MaskTy = toVectorTy(Type::getInt1Ty(I->getContext()), VF);
  IntrinsicCostAttributes ICA(getMaskedDivRemIntrinsic(I->getOpcode()), VecTy,
                              {VecTy, VecTy, MaskTy});
  InstructionCost MaskedCost = TTI.getIntrinsicInstrCost(ICA, Config.CostKind);
  return {ScalarizationCost, MaskedCost};
}

bool LoopVectorizationCostModel::interleavedAccessCanBeWidened(
    Instruction *I, ElementCount VF) const {
  assert(isAccessInterleaved(I) && "Expecting interleaved access.");
  assert(getWideningDecision(I, VF) == CM_Unknown &&
         "Decision should not be set yet.");
  auto *Group = getInterleavedAccessGroup(I);
  assert(Group && "Must have a group.");
  unsigned InterleaveFactor = Group->getFactor();

  // If the instruction's allocated size doesn't equal its type size, it
  // requires padding and will be scalarized.
  auto &DL = I->getDataLayout();
  auto *ScalarTy = getLoadStoreType(I);
  if (hasIrregularType(ScalarTy, DL))
    return false;

  // For scalable vectors, the interleave factors must be <= 8 since we require
  // the (de)interleaveN intrinsics instead of shufflevectors.
  if (VF.isScalable() && InterleaveFactor > 8)
    return false;

  // If the group involves a non-integral pointer, we may not be able to
  // losslessly cast all values to a common type.
  bool ScalarNI = DL.isNonIntegralPointerType(ScalarTy);
  for (Instruction *Member : Group->members()) {
    auto *MemberTy = getLoadStoreType(Member);
    bool MemberNI = DL.isNonIntegralPointerType(MemberTy);
    // Don't coerce non-integral pointers to integers or vice versa.
    if (MemberNI != ScalarNI)
      // TODO: Consider adding special nullptr value case here
      return false;
    if (MemberNI && ScalarNI &&
        ScalarTy->getPointerAddressSpace() !=
            MemberTy->getPointerAddressSpace())
      return false;
  }

  // Check if masking is required.
  // A Group may need masking for one of two reasons: it resides in a block that
  // needs predication, or it was decided to use masking to deal with gaps
  // (either a gap at the end of a load-access that may result in a speculative
  // load, or any gaps in a store-access).
  bool PredicatedAccessRequiresMasking =
      blockNeedsPredicationForAnyReason(I->getParent()) && isMaskRequired(I);
  bool LoadAccessWithGapsRequiresEpilogMasking =
      isa<LoadInst>(I) && Group->requiresScalarEpilogue() &&
      !isEpilogueAllowed();
  bool StoreAccessWithGapsRequiresMasking =
      isa<StoreInst>(I) && !Group->isFull();
  if (!PredicatedAccessRequiresMasking &&
      !LoadAccessWithGapsRequiresEpilogMasking &&
      !StoreAccessWithGapsRequiresMasking)
    return true;

  // If masked interleaving is required, we expect that the user/target had
  // enabled it, because otherwise it either wouldn't have been created or
  // it should have been invalidated by the CostModel.
  assert(useMaskedInterleavedAccesses(Opts, TTI) &&
         "Masked interleave-groups for predicated accesses are not enabled.");

  if (Group->isReverse())
    return false;

  // TODO: Support interleaved access that requires a gap mask for scalable VFs.
  bool NeedsMaskForGaps = LoadAccessWithGapsRequiresEpilogMasking ||
                          StoreAccessWithGapsRequiresMasking;
  if (VF.isScalable() && NeedsMaskForGaps)
    return false;

  return isLegalMaskedLoadOrStore(I, VF);
}

std::optional<LoopVectorizationCostModel::InstWidening>
LoopVectorizationCostModel::memoryInstructionCanBeWidened(Instruction *I,
                                                          ElementCount VF) {
  // Get and ensure we have a valid memory instruction.
  assert((isa<LoadInst, StoreInst>(I)) && "Invalid memory instruction");

  auto *Ptr = getLoadStorePointerOperand(I);
  auto *ScalarTy = getLoadStoreType(I);

  // In order to be widened, the pointer should be consecutive or compressed.
  int Stride = Legal->isConsecutivePtr(ScalarTy, Ptr);

  // Check if the pointer is derived from a conditional induction PHI, which
  // can be widened as a compressstore/expandload.
  if (std::optional<CompressedPtrInfo> PtrInfo =
          Legal->getCompressedPtrInfo(Ptr)) {
    Stride = getStrideFromAddRec(PtrInfo->PtrSCEV, TheLoop, ScalarTy, Ptr, PSE)
                 .value_or(0);
    assert(Stride == 1 && "Compressed memory ops must be consecutive");
  }

  if (!Stride)
    return std::nullopt;

  // If the instruction is a store located in a predicated block, it will be
  // scalarized.
  if (isScalarWithPredication(I, VF))
    return std::nullopt;

  // If the instruction's allocated size doesn't equal it's type size, it
  // requires padding and will be scalarized.
  auto &DL = I->getDataLayout();
  if (hasIrregularType(ScalarTy, DL))
    return std::nullopt;

  return Stride == 1 ? CM_Widen : CM_Widen_Reverse;
}

void LoopVectorizationCostModel::collectLoopUniforms(ElementCount VF) {
  // We should not collect Uniforms more than once per VF. Right now,
  // this function is called from collectUniformsAndScalars(), which
  // already does this check. Collecting Uniforms for VF=1 does not make any
  // sense.

  assert(VF.isVector() && !Uniforms.contains(VF) &&
         "This function should not be visited twice for the same VF");

  // Visit the list of Uniforms. If we find no uniform value, we won't
  // analyze again.  Uniforms.count(VF) will return 1.
  Uniforms[VF].clear();

  // Now we know that the loop is vectorizable!
  // Collect instructions inside the loop that will remain uniform after
  // vectorization.

  // Global values, params and instructions outside of current loop are out of
  // scope.
  auto IsOutOfScope = [&](Value *V) -> bool {
    Instruction *I = dyn_cast<Instruction>(V);
    return (!I || !TheLoop->contains(I));
  };

  // Worklist containing uniform instructions demanding lane 0.
  SetVector<Instruction *> Worklist;

  // Add uniform instructions demanding lane 0 to the worklist. Instructions
  // that require predication must not be considered uniform after
  // vectorization, because that would create an erroneous replicating region
  // where only a single instance out of VF should be formed.
  auto AddToWorklistIfAllowed = [&](Instruction *I) -> void {
    if (IsOutOfScope(I)) {
      LLVM_DEBUG(dbgs() << "LV: Found not uniform due to scope: "
                        << *I << "\n");
      return;
    }
    if (isPredicatedInst(I)) {
      LLVM_DEBUG(
          dbgs() << "LV: Found not uniform due to requiring predication: " << *I
                 << "\n");
      return;
    }
    LLVM_DEBUG(dbgs() << "LV: Found uniform instruction: " << *I << "\n");
    Worklist.insert(I);
  };

  // Start with the conditional branches exiting the loop. If the branch
  // condition is an instruction contained in the loop that is only used by the
  // branch, it is uniform. Note conditions from uncountable early exits are not
  // uniform.
  SmallVector<BasicBlock *> Exiting;
  TheLoop->getExitingBlocks(Exiting);
  for (BasicBlock *E : Exiting) {
    if (Legal->hasUncountableEarlyExit() && TheLoop->getLoopLatch() != E)
      continue;
    auto *Cmp = dyn_cast<Instruction>(E->getTerminator()->getOperand(0));
    if (!Cmp || !TheLoop->contains(Cmp) || !Cmp->hasOneUse())
      continue;

    // If we have an exit condition that is actually two conditions (one
    // countable and the other uncountable) combined via an or, only add the
    // countable comparison as a uniform value.
    if (Legal->hasUncountableExitWithSideEffects() &&
        TheLoop->getLoopLatch() == E) {
      if (Instruction *Countable =
              Legal->findCountableComparisonInCombinedCondition(Cmp)) {
        if (Countable->hasOneUse())
          AddToWorklistIfAllowed(Countable);
        continue;
      }
    }

    // Normal exit comparisons are uniform.
    AddToWorklistIfAllowed(Cmp);
  }

  auto PrevVF = VF.divideCoefficientBy(2);
  // Return true if all lanes perform the same memory operation, and we can
  // thus choose to execute only one.
  auto IsUniformMemOpUse = [&](Instruction *I) {
    // If the value was already known to not be uniform for the previous
    // (smaller VF), it cannot be uniform for the larger VF.
    if (PrevVF.isVector()) {
      auto Iter = Uniforms.find(PrevVF);
      if (Iter != Uniforms.end() && !Iter->second.contains(I))
        return false;
    }
    if (!isUniformMemOp(*I, VF))
      return false;
    if (isa<LoadInst>(I))
      // Loading the same address always produces the same result - at least
      // assuming aliasing and ordering which have already been checked.
      return true;
    // Storing the same value on every iteration.
    return TheLoop->isLoopInvariant(cast<StoreInst>(I)->getValueOperand());
  };

  // Scan the loop for instructions which are known to have only lane 0
  // demanded.
  for (auto *BB : TheLoop->blocks())
    for (auto &I : *BB) {
      if (IntrinsicInst *II = dyn_cast<IntrinsicInst>(&I)) {
        switch (II->getIntrinsicID()) {
        case Intrinsic::sideeffect:
        case Intrinsic::experimental_noalias_scope_decl:
        case Intrinsic::assume:
        case Intrinsic::lifetime_start:
        case Intrinsic::lifetime_end:
          if (TheLoop->hasLoopInvariantOperands(&I))
            AddToWorklistIfAllowed(&I);
          break;
        default:
          break;
        }
      }

      if (auto *EVI = dyn_cast<ExtractValueInst>(&I)) {
        if (IsOutOfScope(EVI->getAggregateOperand())) {
          AddToWorklistIfAllowed(EVI);
          continue;
        }
        // Only ExtractValue instructions where the aggregate value comes from a
        // call are allowed to be non-uniform.
        assert(isa<CallInst>(EVI->getAggregateOperand()) &&
               "Expected aggregate value to be call return value");
      }

      // If there's no pointer operand, there's nothing to do.
      auto *Ptr = getLoadStorePointerOperand(&I);
      if (!Ptr)
        continue;

      // If the pointer can be proven to be uniform, always add it to the
      // worklist.
      if (isa<Instruction>(Ptr) && isUniform(Ptr, VF))
        AddToWorklistIfAllowed(cast<Instruction>(Ptr));

      if (IsUniformMemOpUse(&I))
        AddToWorklistIfAllowed(&I);
    }

  // Expand Worklist in topological order: whenever a new instruction
  // is added , its users should be already inside Worklist.  It ensures
  // a uniform instruction will only be used by uniform instructions.
  unsigned Idx = 0;
  while (Idx != Worklist.size()) {
    Instruction *I = Worklist[Idx++];

    for (auto *OV : I->operand_values()) {
      // isOutOfScope operands cannot be uniform instructions.
      if (IsOutOfScope(OV))
        continue;
      // First order recurrence Phi's should typically be considered
      // non-uniform.
      auto *OP = dyn_cast<PHINode>(OV);
      if (OP && Legal->isFixedOrderRecurrence(OP))
        continue;
      // If all the users of the operand are uniform, then add the
      // operand into the uniform worklist.
      auto *OI = cast<Instruction>(OV);
      if (llvm::all_of(OI->users(), [&](User *U) -> bool {
            auto *J = cast<Instruction>(U);
            return Worklist.count(J);
          }))
        AddToWorklistIfAllowed(OI);
    }
  }

  // For an instruction to be added into Worklist above, all its users inside
  // the loop should also be in Worklist. However, this condition cannot be
  // true for phi nodes that form a cyclic dependence. We must process phi
  // nodes separately. An induction variable will remain uniform if all users
  // of the induction variable and induction variable update remain uniform.
  // The code below handles both pointer and non-pointer induction variables.
  BasicBlock *Latch = TheLoop->getLoopLatch();
  for (PHINode *Ind : Legal->getInductionVars().keys()) {
    auto *IndUpdate = cast<Instruction>(Ind->getIncomingValueForBlock(Latch));

    // Determine if all users of the induction variable are uniform after
    // vectorization.
    bool UniformInd = all_of(Ind->users(), [&](User *U) -> bool {
      auto *I = cast<Instruction>(U);
      return I == IndUpdate || !TheLoop->contains(I) || Worklist.count(I);
    });
    if (!UniformInd)
      continue;

    // Determine if all users of the induction variable update instruction are
    // uniform after vectorization.
    bool UniformIndUpdate = all_of(IndUpdate->users(), [&](User *U) -> bool {
      auto *I = cast<Instruction>(U);
      return I == Ind || Worklist.count(I);
    });
    if (!UniformIndUpdate)
      continue;

    // The induction variable and its update instruction will remain uniform.
    AddToWorklistIfAllowed(Ind);
    AddToWorklistIfAllowed(IndUpdate);
  }

  Uniforms[VF].insert_range(Worklist);
}

static const LoadInst *
matchByteCountTableLoad(const Loop &L, const LoopVectorizationLegality &Legal,
                        const TargetTransformInfo &TTI, ElementCount VF);

static constexpr ElementCount WiderByteCountVF = ElementCount::getFixed(8);
static constexpr ElementCount FullByteCountVF = ElementCount::getFixed(16);

static bool hasCheapByteCountPopcount(const TargetTransformInfo &TTI,
                                      IntegerType *AccTy,
                                      TTI::TargetCostKind CostKind) {
  auto *MaskTy = IntegerType::get(AccTy->getContext(),
                                  FullByteCountVF.getFixedValue());
  IntrinsicCostAttributes Popcount(Intrinsic::ctpop, MaskTy, {MaskTy});
  auto PopcountCost = TTI.getIntrinsicInstrCost(Popcount, CostKind);
  auto AddCost = TTI.getArithmeticInstrCost(Instruction::Add, AccTy, CostKind);
  return PopcountCost.isValid() && AddCost.isValid() && PopcountCost <= AddCost;
}

static bool canCountFullByteVector(const TargetTransformInfo &TTI, Type *AccTy,
                                   TTI::TargetCostKind CostKind) {
  LLVMContext &Ctx = AccTy->getContext();
  auto *Bytes = VectorType::get(Type::getInt8Ty(Ctx), FullByteCountVF);
  if (TTI.getNumberOfParts(Bytes) != 1)
    return false;
  auto CountCost = [&](ElementCount VF) {
    auto *Mask = VectorType::get(Type::getInt1Ty(Ctx), VF);
    return TTI.getExtendedReductionCost(Instruction::Add, /*IsUnsigned=*/true,
                                        AccTy, Mask, /*FMF=*/{}, CostKind);
  };
  // Use one reduction if counting the entire byte vector costs less than
  // counting two halves.
  auto FullCost = CountCost(FullByteCountVF);
  auto HalfCost = CountCost(WiderByteCountVF);
  return FullCost.isValid() && HalfCost.isValid() && FullCost < 2 * HalfCost;
}

FixedScalableVFPair
LoopVectorizationCostModel::computeMaxVF(ElementCount UserVF, unsigned UserIC) {
  // Make sure once we return PartialAliasMaskingStatus is not "NotDecided".
  scope_exit EnsureAliasMaskingStatusIsDecidedOnReturn([this] {
    if (PartialAliasMaskingStatus == AliasMaskingStatus::NotDecided)
      PartialAliasMaskingStatus = AliasMaskingStatus::Disabled;
  });

  // For outer loops, use simple type-based heuristic VF. No cost model or
  // memory dependence analysis is available.
  if (!TheLoop->isInnermost()) {
    return Config.computeVPlanOuterloopVF(UserVF);
  }

  if (Legal->getRuntimePointerChecking()->Need && TTI.hasBranchDivergence()) {
    // TODO: It may be useful to do since it's still likely to be dynamically
    // uniform if the target can skip.
    reportVectorizationFailure(
        "Not inserting runtime ptr check for divergent target",
        "runtime pointer checks needed. Not enabled for divergent target",
        "CantVersionLoopWithDivergentTarget", ORE, TheLoop);
    return FixedScalableVFPair::getNone();
  }

  ScalarEvolution *SE = PSE.getSE();
  ElementCount TC = getSmallConstantTripCount(SE, TheLoop);
  unsigned MaxTC = PSE.getSmallConstantMaxTripCount();
  if (!MaxTC && EpilogueLoweringStatus == CM_EpilogueAllowed)
    MaxTC = getMaxTCFromNonZeroRange(PSE, TheLoop);
  LLVM_DEBUG(dbgs() << "LV: Found trip count: " << TC << '\n');
  if (TC != ElementCount::getFixed(MaxTC))
    LLVM_DEBUG(dbgs() << "LV: Found maximum trip count: " << MaxTC << '\n');
  if (TC.isScalar()) {
    reportVectorizationFailure(
        "Single iteration (non) loop",
        "loop trip count is one, irrelevant for vectorization",
        "SingleIterationLoop", ORE, TheLoop);
    return FixedScalableVFPair::getNone();
  }

  // If BTC matches the widest induction type and is -1 then the trip count
  // computation will wrap to 0 and the vector trip count will be 0. Do not try
  // to vectorize.
  const SCEV *BTC = SE->getBackedgeTakenCount(TheLoop);
  if (!isa<SCEVCouldNotCompute>(BTC) &&
      BTC->getType()->getScalarSizeInBits() >=
          Legal->getWidestInductionType()->getScalarSizeInBits() &&
      SE->isKnownPredicate(CmpInst::ICMP_EQ, BTC,
                           SE->getMinusOne(BTC->getType()))) {
    reportVectorizationFailure(
        "Trip count computation wrapped",
        "backedge-taken count is -1, loop trip count wrapped to 0",
        "TripCountWrapped", ORE, TheLoop);
    return FixedScalableVFPair::getNone();
  }

  assert(WideningDecisions.empty() && Uniforms.empty() && Scalars.empty() &&
         "No cost-modeling decisions should have been taken at this point");

  switch (EpilogueLoweringStatus) {
  case CM_EpilogueAllowed: {
    bool RequiresScalarEpilogue = requiresScalarEpilogue(true);
    auto MaxVFs = Config.computeFeasibleMaxVF(MaxTC, UserVF, UserIC, false,
                                             RequiresScalarEpilogue);
    uint64_t MinTC = WiderByteCountVF.getFixedValue() *
                         std::max<uint64_t>(UserIC, 1) +
                     RequiresScalarEpilogue;
    // A byte count can benefit from doubling the VF even if its accumulator
    // must be split across two registers. The wider plan must eliminate the
    // table lookup and win the usual cost comparison.
    if (!UserVF && !Config.OptForSize && !TheFunction->hasOptSize() &&
        Opts.vectorizer_maximize_bandwidth != BoolOrDefault::False &&
        MaxVFs.FixedVF == WiderByteCountVF.divideCoefficientBy(2) &&
        !MaxVFs.ScalableVF && (!MaxTC || MaxTC >= MinTC) &&
        TTI.getRegisterBitWidth(TTI::RGK_FixedWidthVector) ==
            TypeSize::getFixed(256) &&
        Legal->isSafeForAnyVectorWidth()) {
      WiderByteCountTableLoad =
          matchByteCountTableLoad(*TheLoop, *Legal, TTI, WiderByteCountVF);
      if (WiderByteCountTableLoad) {
        MaxVFs.FixedVF = WiderByteCountVF;
        const auto &Reduction = *Legal->getReductionVars().begin();
        auto *AccTy = cast<IntegerType>(Reduction.first->getType());
        UseEfficientByteCount = hasCheapByteCountPopcount(TTI, AccTy,
                                                         Config.CostKind);
        if (UseEfficientByteCount && !UserIC &&
            !Opts.force_target_max_vector_interleave.has_value() &&
            (!MaxTC ||
             MaxTC >= FullByteCountVF.getFixedValue() + RequiresScalarEpilogue) &&
            TTI.isLegalToVectorizeReduction(Reduction.second, FullByteCountVF) &&
            canCountFullByteVector(TTI, AccTy, Config.CostKind))
          MaxVFs.FixedVF = FullByteCountVF;
      }
    }
    return MaxVFs;
  }
  case CM_EpilogueNotAllowedFoldTail:
    [[fallthrough]];
  case CM_EpilogueNotNeededFoldTail:
    LLVM_DEBUG(dbgs() << "LV: tail-folding hint/switch found.\n"
                      << "LV: Not allowing epilogue, creating tail-folded "
                      << "vector loop.\n");
    break;
  case CM_EpilogueNotAllowedLowTripLoop:
    LLVM_DEBUG(dbgs() << "LV: Not allowing epilogue due to low trip "
                      << "count.\n");
    break;
  case CM_EpilogueNotAllowedOptSize:
    LLVM_DEBUG(dbgs() << "LV: Not allowing epilogue due to -Os/-Oz.\n");

    // Bail if runtime checks are required, which are not good when optimising
    // for size.
    if (Config.runtimeChecksRequired())
      return FixedScalableVFPair::getNone();

    break;
  }

  // Now try the tail folding

  // Invalidate interleave groups that require an epilogue if we can't mask
  // the interleave-group.
  if (!useMaskedInterleavedAccesses(Opts, TTI)) {
    // Note: There is no need to invalidate any cost modeling decisions here, as
    // none were taken so far (see assertion above).
    InterleaveInfo.invalidateGroupsRequiringScalarEpilogue();
  }

  FixedScalableVFPair MaxFactors = Config.computeFeasibleMaxVF(
      MaxTC, UserVF, UserIC, true, requiresScalarEpilogue(true));

  // Avoid tail folding if the trip count is known to be a multiple of any VF
  // we choose.
  std::optional<uint64_t> MaxPowerOf2RuntimeVF =
      MaxFactors.FixedVF.getFixedValue();
  if (MaxFactors.ScalableVF) {
    if (std::optional<uint64_t> MaxRuntimeScalableVF =
            getMaxRuntimeElementCount(MaxFactors.ScalableVF, *TheFunction))
      MaxPowerOf2RuntimeVF =
          std::max(*MaxPowerOf2RuntimeVF, *MaxRuntimeScalableVF);
    else
      MaxPowerOf2RuntimeVF = std::nullopt; // Stick with tail-folding for now.
  }

  // TODO: Make NoScalarEpilogueNeeded lambda a separate function to be used
  // only for main loop VF not also epilogueVF. Using it for epilogueVF against
  // full TC is inaccurate.
  auto NoScalarEpilogueNeeded = [this, &UserIC](uint64_t MaxRuntimeVF) {
    // Return false if the loop is neither a single-latch-exit loop nor an
    // early-exit loop as tail-folding is not supported in that case.
    if (TheLoop->getExitingBlock() != TheLoop->getLoopLatch() &&
        !Legal->hasUncountableEarlyExit())
      return false;
    uint64_t MaxVFtimesIC = MaxRuntimeVF * std::max<uint64_t>(UserIC, 1);
    ScalarEvolution *SE = PSE.getSE();
    const SCEV *BackedgeTakenCount = Legal->getBackedgeTakenCount();
    const SCEV *ExitCount = SE->getAddExpr(
        BackedgeTakenCount, SE->getOne(BackedgeTakenCount->getType()));
    const SCEV *Rem = SE->getURemExpr(
        SE->applyLoopGuards(ExitCount, TheLoop),
        SE->getConstant(BackedgeTakenCount->getType(), MaxVFtimesIC));
    return Rem->isZero();
  };

  if (MaxPowerOf2RuntimeVF > 0u) {
    assert((UserVF.isNonZero() || isPowerOf2_64(*MaxPowerOf2RuntimeVF)) &&
           "MaxFixedVF must be a power of 2");
    if (NoScalarEpilogueNeeded(*MaxPowerOf2RuntimeVF)) {
      // Accept MaxFixedVF if we do not have a tail.
      LLVM_DEBUG(dbgs() << "LV: No tail will remain for any chosen VF.\n");
      return MaxFactors;
    }
  }

  auto ExpectedTC = getSmallBestKnownTC(Opts, PSE, TheLoop);
  if (ExpectedTC && ExpectedTC->isFixed() &&
      ExpectedTC->getFixedValue() <=
          TTI.getMinTripCountTailFoldingThreshold()) {
    // If we have a low-trip-count, or optimize for code size, and the
    // fixed-width VF is known to divide the trip count the fixed-width factor
    // in preference to allow the generation of a non-predicated loop.
    if ((EpilogueLoweringStatus == CM_EpilogueNotAllowedLowTripLoop ||
         EpilogueLoweringStatus == CM_EpilogueNotAllowedOptSize) &&
        NoScalarEpilogueNeeded(MaxFactors.FixedVF.getFixedValue())) {
      LLVM_DEBUG(dbgs() << "LV: Picking a fixed-width so that no tail will "
                           "remain for any chosen VF.\n");
      MaxFactors.ScalableVF = ElementCount::getScalable(0);
      return MaxFactors;
    }

    // Allow cases where the ExactTC == (VF * IC) + 1.
    //
    // This produces 1 vector iteration, and 1 scalar iteration with no
    // remainder. Later passes will eliminate the loop and leave straight-line
    // code as the both iteration counts are statically known.
    //
    // If a function is marked as minsize/optsize or OptForSize is set, do not
    // allow this form of transformation as this will increase CodeSize.
    //
    // For loops with small bodies, the cost model is not currently reliable
    // enough to accurately determine if vectorization is beneficial.
    unsigned EffectiveIC = UserIC > 0 ? UserIC : 1;
    unsigned MaxVFForTC = llvm::bit_floor(TC.getFixedValue());
    if (TC.getFixedValue() - MaxVFForTC == 1 && MaxVFForTC / EffectiveIC > 1 &&
        MaxVFForTC <= (MaxFactors.FixedVF.getFixedValue() * EffectiveIC) &&
        !Config.OptForSize) {
      unsigned NumOfInstructions = llvm::sum_of(
          llvm::map_range(TheLoop->blocks(),
                          [](BasicBlock *BB) { return BB->size(); }),
          unsigned(0));
      if (NumOfInstructions > Opts.low_trip_count_loop_body_size_limit) {
        unsigned VF = MaxVFForTC / EffectiveIC;
        LLVM_DEBUG(dbgs() << "LV: Picking MaxVF=" << VF
                          << " with 1 scalar iteration remaining.\n");
        MaxFactors.FixedVF = ElementCount::getFixed(VF);
        MaxFactors.ScalableVF = ElementCount::getScalable(0);
        return MaxFactors;
      }
    }

    reportVectorizationFailure(
        "The trip count is below the minial threshold value.",
        "loop trip count is too low, avoiding vectorization", "LowTripCount",
        ORE, TheLoop);
    return FixedScalableVFPair::getNone();
  }

  // If we don't know the precise trip count, or if the trip count that we
  // found modulo the vectorization factor is not zero, try to fold the tail
  // by masking.
  // FIXME: look for a smaller MaxVF that does divide TC rather than masking.
  bool ContainsScalableVF = MaxFactors.ScalableVF.isNonZero();
  setTailFoldingStyle(ContainsScalableVF, UserIC);
  if (foldTailByMasking()) {
    if (foldTailWithEVL()) {
      LLVM_DEBUG(
          dbgs()
          << "LV: tail is folded with EVL, forcing unroll factor to be 1. Will "
             "try to generate VP Intrinsics with scalable vector "
             "factors only.\n");
      // Tail folded loop using VP intrinsics restricts the VF to be scalable
      // for now.
      // TODO: extend it for fixed vectors, if required.
      assert(ContainsScalableVF && "Expected scalable vector factor.");

      MaxFactors.FixedVF = ElementCount::getFixed(1);
    } else {
      tryToEnablePartialAliasMasking();
    }
    return MaxFactors;
  }

  // If there was a tail-folding hint/switch, but we can't fold the tail by
  // masking, fallback to a vectorization with an epilogue.
  if (EpilogueLoweringStatus == CM_EpilogueNotNeededFoldTail) {
    LLVM_DEBUG(dbgs() << "LV: Cannot fold tail by masking: vectorize with an "
                         "epilogue instead.\n");
    EpilogueLoweringStatus = CM_EpilogueAllowed;
    return MaxFactors;
  }

  if (EpilogueLoweringStatus == CM_EpilogueNotAllowedFoldTail) {
    LLVM_DEBUG(dbgs() << "LV: Can't fold tail by masking: don't vectorize\n");
    return FixedScalableVFPair::getNone();
  }

  if (TC.isZero()) {
    reportVectorizationFailure(
        "unable to calculate the loop count due to complex control flow",
        "UnknownLoopCountComplexCFG", ORE, TheLoop);
    return FixedScalableVFPair::getNone();
  }

  reportVectorizationFailure(
      "Cannot optimize for size and vectorize at the same time.",
      "cannot optimize for size and vectorize at the same time. "
      "Enable vectorization of this loop with '#pragma clang loop "
      "vectorize(enable)' when compiling with -Os/-Oz",
      "NoTailLoopWithOptForSize", ORE, TheLoop);
  return FixedScalableVFPair::getNone();
}

void LoopVectorizationPlanner::emitInvalidCostRemarks(
    OptimizationRemarkEmitter *ORE) {
  using RecipeVFPair = std::pair<VPRecipeBase *, ElementCount>;
  SmallVector<RecipeVFPair> InvalidCosts;
  for (const auto &Plan : VPlans) {
    // Skip cost remarks when Plan is not compatible with the CM.
    // Specifically for the case of epilogue tail-folded Plans.
    if (Plan->hasTailFolded() != CM->foldTailByMasking())
      continue;
    for (ElementCount VF : Plan->vectorFactors()) {
      // The VPlan-based cost model is designed for computing vector cost.
      // Querying VPlan-based cost model with a scalar VF will cause some
      // errors because we expect the VF is vector for most of the widen
      // recipes.
      if (VF.isScalar())
        continue;

      VPCostContext CostCtx(*TLI, *Plan, *CM, Config,
                            /*ReusePrintingSlotTracker=*/true);
      precomputeCosts(*Plan, VF, CostCtx);
      auto Iter = vp_depth_first_deep(Plan->getVectorLoopRegion()->getEntry());
      for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(Iter)) {
        for (auto &R : *VPBB) {
          if (!R.cost(VF, CostCtx).isValid())
            InvalidCosts.emplace_back(&R, VF);
        }
      }
    }
  }
  if (InvalidCosts.empty())
    return;

  // Emit a report of VFs with invalid costs in the loop.

  // Group the remarks per recipe, keeping the recipe order from InvalidCosts.
  DenseMap<VPRecipeBase *, unsigned> Numbering;
  unsigned I = 0;
  for (auto &Pair : InvalidCosts)
    if (Numbering.try_emplace(Pair.first, I).second)
      ++I;

  // Sort the list, first on recipe(number) then on VF.
  sort(InvalidCosts, [&Numbering](RecipeVFPair &A, RecipeVFPair &B) {
    unsigned NA = Numbering[A.first];
    unsigned NB = Numbering[B.first];
    if (NA != NB)
      return NA < NB;
    return ElementCount::isKnownLT(A.second, B.second);
  });

  // For a list of ordered recipe-VF pairs:
  //   [(load, VF1), (load, VF2), (store, VF1)]
  // group the recipes together to emit separate remarks for:
  //   load  (VF1, VF2)
  //   store (VF1)
  auto Tail = ArrayRef<RecipeVFPair>(InvalidCosts);
  auto Subset = ArrayRef<RecipeVFPair>();
  do {
    if (Subset.empty())
      Subset = Tail.take_front(1);

    VPRecipeBase *R = Subset.front().first;

    unsigned Opcode =
        TypeSwitch<const VPRecipeBase *, unsigned>(R)
            .Case([](const VPHeaderPHIRecipe *R) { return Instruction::PHI; })
            .Case(
                [](const VPWidenStoreRecipe *R) { return Instruction::Store; })
            .Case([](const VPWidenLoadRecipe *R) { return Instruction::Load; })
            .Case([](const VPWidenStoreEVLRecipe *R) {
              return Instruction::Store;
            })
            .Case(
                [](const VPWidenLoadEVLRecipe *R) { return Instruction::Load; })
            .Case<VPWidenCallRecipe, VPWidenIntrinsicRecipe>(
                [](const auto *R) { return Instruction::Call; })
            .Case<VPInstruction, VPWidenRecipe, VPReplicateRecipe,
                  VPWidenCastRecipe>(
                [](const auto *R) { return R->getOpcode(); })
            .Case([](const VPInterleaveRecipe *R) {
              return R->getStoredValues().empty() ? Instruction::Load
                                                  : Instruction::Store;
            })
            .Case([](const VPReductionRecipe *R) {
              return RecurrenceDescriptor::getOpcode(R->getRecurrenceKind());
            })
            .Case([](const VPBranchOnMaskRecipe *) {
              return Instruction::CondBr;
            });

    // If the next recipe is different, or if there are no other pairs,
    // emit a remark for the collated subset. e.g.
    //   [(load, VF1), (load, VF2))]
    // to emit:
    //  remark: invalid costs for 'load' at VF=(VF1, VF2)
    if (Subset == Tail || Tail[Subset.size()].first != R) {
      std::string OutString;
      raw_string_ostream OS(OutString);
      assert(!Subset.empty() && "Unexpected empty range");
      OS << "Recipe with invalid costs prevented vectorization at VF=(";
      for (const auto &Pair : Subset)
        OS << (Pair.second == Subset.front().second ? "" : ", ") << Pair.second;
      OS << "):";
      if (Opcode == Instruction::Call) {
        StringRef Name = "";
        if (auto *Int = dyn_cast<VPWidenIntrinsicRecipe>(R)) {
          Name = Int->getIntrinsicName();
        } else {
          auto *WidenCall = dyn_cast<VPWidenCallRecipe>(R);
          Function *CalledFn =
              WidenCall
                  ? WidenCall->getCalledScalarFunction()
                  : cast<Function>(R->getLastOperand()->getLiveInIRValue());
          Name = CalledFn->getName();
        }
        OS << " call to " << Name;
      } else
        OS << " " << Instruction::getOpcodeName(Opcode);
      reportVectorizationInfo(OutString, "InvalidCost", ORE, OrigLoop, nullptr,
                              R->getDebugLoc());
      Tail = Tail.drop_front(Subset.size());
      Subset = {};
    } else
      // Grow the subset by one element
      Subset = Tail.take_front(Subset.size() + 1);
  } while (!Tail.empty());
}

/// Check if any recipe of \p Plan will generate a vector value, which will be
/// assigned a vector register.
static bool willGenerateVectors(VPlan &Plan, ElementCount VF,
                                const TargetTransformInfo &TTI) {
  assert(VF.isVector() && "Checking a scalar VF?");
  DenseSet<VPRecipeBase *> EphemeralRecipes;
  collectEphemeralRecipesForVPlan(Plan, EphemeralRecipes);
  // Set of already visited types.
  DenseSet<Type *> Visited;
  for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
           vp_depth_first_shallow(Plan.getVectorLoopRegion()->getEntry()))) {
    for (VPRecipeBase &R : *VPBB) {
      if (EphemeralRecipes.contains(&R))
        continue;
      // Continue early if the recipe is considered to not produce a vector
      // result. Note that this includes VPInstruction where some opcodes may
      // produce a vector, to preserve existing behavior as VPInstructions model
      // aspects not directly mapped to existing IR instructions.
      switch (R.getVPRecipeID()) {
      case VPRecipeBase::VPDerivedIVSC:
      case VPRecipeBase::VPScalarIVStepsSC:
      case VPRecipeBase::VPReplicateSC:
      case VPRecipeBase::VPInstructionSC:
      case VPRecipeBase::VPCurrentIterationPHISC:
      case VPRecipeBase::VPVectorPointerSC:
      case VPRecipeBase::VPVectorEndPointerSC:
      case VPRecipeBase::VPExpandSCEVSC:
      case VPRecipeBase::VPPredInstPHISC:
      case VPRecipeBase::VPBranchOnMaskSC:
      case VPRecipeBase::VPConditionalInductionPHISC:
        continue;
      case VPRecipeBase::VPReductionSC:
      case VPRecipeBase::VPActiveLaneMaskPHISC:
      case VPRecipeBase::VPWidenCallSC:
      case VPRecipeBase::VPWidenCanonicalIVSC:
      case VPRecipeBase::VPWidenCastSC:
      case VPRecipeBase::VPWidenGEPSC:
      case VPRecipeBase::VPWidenIntrinsicSC:
      case VPRecipeBase::VPWidenMemIntrinsicSC:
      case VPRecipeBase::VPWidenSC:
      case VPRecipeBase::VPBlendSC:
      case VPRecipeBase::VPFirstOrderRecurrencePHISC:
      case VPRecipeBase::VPHistogramSC:
      case VPRecipeBase::VPWidenPHISC:
      case VPRecipeBase::VPWidenIntOrFpInductionSC:
      case VPRecipeBase::VPWidenPointerInductionSC:
      case VPRecipeBase::VPReductionPHISC:
      case VPRecipeBase::VPInterleaveEVLSC:
      case VPRecipeBase::VPInterleaveSC:
      case VPRecipeBase::VPWidenLoadEVLSC:
      case VPRecipeBase::VPWidenLoadSC:
      case VPRecipeBase::VPWidenStoreEVLSC:
      case VPRecipeBase::VPWidenStoreSC:
        break;
      default:
        llvm_unreachable("unhandled recipe");
      }

      auto WillGenerateTargetVectors = [&TTI, VF](Type *VectorTy) {
        unsigned NumLegalParts = TTI.getNumberOfParts(VectorTy);
        if (!NumLegalParts)
          return false;
        if (VF.isScalable()) {
          // <vscale x 1 x iN> is assumed to be profitable over iN because
          // scalable registers are a distinct register class from scalar
          // ones. If we ever find a target which wants to lower scalable
          // vectors back to scalars, we'll need to update this code to
          // explicitly ask TTI about the register class uses for each part.
          return NumLegalParts <= VF.getKnownMinValue();
        }
        // Two or more elements that share a register - are vectorized.
        return NumLegalParts < VF.getFixedValue();
      };

      // If no def nor is a store, e.g., branches, continue - no value to check.
      if (R.getNumDefinedValues() == 0 &&
          !isa<VPWidenStoreRecipe, VPWidenStoreEVLRecipe, VPInterleaveBase>(&R))
        continue;
      // For multi-def recipes, currently only interleaved loads, suffice to
      // check first def only.
      // For stores check their stored value; for interleaved stores suffice
      // the check first stored value only. In all cases this is the second
      // operand.
      VPValue *ToCheck =
          R.getNumDefinedValues() >= 1 ? R.getVPValue(0) : R.getOperand(1);
      Type *ScalarTy = ToCheck->getScalarType();
      if (!Visited.insert({ScalarTy}).second)
        continue;
      Type *WideTy = toVectorizedTy(ScalarTy, VF);
      if (any_of(getContainedTypes(WideTy), WillGenerateTargetVectors))
        return true;
    }
  }

  return false;
}

static bool hasReplicatorRegion(VPlan &Plan) {
  return any_of(VPBlockUtils::blocksOnly<VPRegionBlock>(vp_depth_first_shallow(
                    Plan.getVectorLoopRegion()->getEntry())),
                [](auto *VPRB) { return VPRB->isReplicator(); });
}

/// Returns true if the VPlan contains a VPReductionPHIRecipe with
/// FindLast recurrence kind.
static bool hasFindLastReductionPhi(VPlan &Plan) {
  return any_of(make_isa_range<VPReductionPHIRecipe>(
                    Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis()),
                [](VPReductionPHIRecipe &RedPhi) {
                  return RecurrenceDescriptor::isFindLastRecurrenceKind(
                      RedPhi.getRecurrenceKind());
                });
}

/// Returns true if the VPlan contains a VPConditionalInductionPHIRecipe.
static bool hasConditionalInductionPhi(VPlan &Plan) {
  return any_of(Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis(),
                IsaPred<VPConditionalInductionPHIRecipe>);
}

/// Determine how to lower the epilogue for the vector epilogue loop.
/// Check if there are any conflicts that prevent tail-folding the epilogue.
/// \return CM_EpilogueNotNeededFoldTail if epilogue tail-folding is possible,
/// otherwise CM_EpilogueAllowed.
static EpilogueLowering getEpilogueTailLowering(
    const VectorizeOptions &Opts, const LoopVectorizationCostModel &MainCM,
    const Loop *L, OptimizationRemarkEmitter *ORE,
    LoopVectorizationLegality &LVL, const LoopVectorizeHints &Hints,
    const TargetTransformInfo *TTI) {
  // Epilogue TF is only enabled when explicitly requested via command line.
  if (Opts.epilogue_tail_folding_policy != TailFoldingPolicyTy::PreferFoldTail)
    return CM_EpilogueAllowed;

  if (!Opts.enable_epilogue_vectorization) {
    reportVectorizationInfo(
        "Options conflict, epilogue vectorization is disallowed while "
        "epilogue tail-folding allowed!",
        "UnsupportedEpilogueTailFoldingPolicy", ORE, L);
    return CM_EpilogueAllowed;
  }

  if (!Hints.getWidth() || !hasForcedEpilogueVF()) {
    reportVectorizationInfo("For now, epilogue tail-folding can't be "
                            "applied without forced main/epilogue loop VF",
                            "UnsupportedEpilogueTailFoldingPolicy", ORE, L);
    return CM_EpilogueAllowed;
  }

  if (ElementCount::isKnownLE(Hints.getWidth(), EpilogueVectorizationForceVF)) {
    reportVectorizationInfo("For now, epilogue tail-folding can't be applied "
                            "when VF of the main loop <= VF of the epilogue",
                            "UnsupportedEpilogueTailFoldingPolicy", ORE, L);
    return CM_EpilogueAllowed;
  }

  if (!L->isInnermost()) {
    reportVectorizationInfo(
        "Epilogue tail-folding is not supported for outer loop",
        "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  // If scalar epilogue is explicitly required, we can't apply TF.
  if (MainCM.requiresScalarEpilogue(/*IsVectorizing*/ true)) {
    reportVectorizationInfo(
        "Epilogue tail-folding can't be applied because scalar epilogue is "
        "required. Fall back to a normal epilogue",
        "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  // If having epilogue is NOT allowed, then no epilogue to apply TF for.
  if (!MainCM.isEpilogueAllowed()) {
    reportVectorizationInfo("Not applying tail-folding to the epilogue, since "
                            "no epilogue is allowed.",
                            "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  if (L->getExitingBlock() != L->getLoopLatch() ||
      LVL.hasUncountableEarlyExit()) {
    reportVectorizationInfo(
        "Epilogue tail-folding is not supported yet for early-exit loops",
        "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  // The epilogue reuses the main loop's interleave groups, so it can't be
  // tail-folded if the target can't mask interleaved accesses.
  // TODO: Add support once the epilogue has its own IAI, separate from the main
  // loop's.
  if (MainCM.InterleaveInfo.hasGroups() &&
      !useMaskedInterleavedAccesses(Opts, *TTI)) {
    reportVectorizationInfo(
        "Epilogue tail-folding is not supported with interleaved accesses "
        "when masking them isn't supported",
        "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  if (Opts.force_partial_aliasing_vectorization) {
    reportVectorizationInfo(
        "Epilogue tail-folding is not supported with alias masking",
        "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  if (!LVL.getFixedOrderRecurrences().empty()) {
    reportVectorizationInfo(
        "Epilogue tail-folding is not supported with fixed-order recurrence",
        "InvalidTailFoldedEpilogue", ORE, L);
    return CM_EpilogueAllowed;
  }

  // TODO: This is conservative: it rejects any target that prefers EVL, even
  // for fixed-width epilogue VFs where EVL won't be chosen. Move this check to
  // where the epilogue's TF style is known once epilogue TF is supported.
  TailFoldingStyle TFStyle = Opts.force_tail_folding_style.value_or(
      TTI->getPreferredTailFoldingStyle());
  // TODO: Remove once EVL recipes support cloning.
  if (TFStyle == TailFoldingStyle::DataWithEVL) {
    reportVectorizationInfo("Epilogue tail-folding is not supported yet with "
                            "EVL-based tail-folding",
                            "UnsupportedEpilogueTailFoldingPolicy", ORE, L);
    return CM_EpilogueAllowed;
  }

  // We can apply tail-folding on the vectorized epilogue loop.
  return CM_EpilogueNotNeededFoldTail;
}

bool VFSelectionContext::isEpilogueVectorizationProfitable(
    const ElementCount VF, const unsigned IC) const {
  // FIXME: We need a much better cost-model to take different parameters such
  // as register pressure, code size increase and cost of extra branches into
  // account. For now we apply a very crude heuristic and only consider loops
  // with vectorization factors larger than a certain value.

  // Allow the target to opt out.
  if (!TTI.preferEpilogueVectorization(VF * IC))
    return false;

  unsigned MinVFThreshold = Opts.epilogue_vectorization_minimum_VF.value_or(
      TTI.getEpilogueVectorizationMinVF());
  return estimateElementCount(VF * IC, getVScaleForTuning()) >= MinVFThreshold;
}

std::unique_ptr<VPlan> LoopVectorizationPlanner::selectBestEpiloguePlan(
    VPlan &MainPlan, ElementCount MainLoopVF, unsigned IC,
    bool ScalarEpilogueAllowed) {
  if (!Opts.enable_epilogue_vectorization) {
    LLVM_DEBUG(dbgs() << "LEV: Epilogue vectorization is disabled.\n");
    return nullptr;
  }

  if (!ScalarEpilogueAllowed) {
    LLVM_DEBUG(dbgs() << "LEV: Unable to vectorize epilogue because no "
                         "epilogue is allowed.\n");
    return nullptr;
  }

  if (vputils::findIncomingAliasMask(MainPlan)) {
    LLVM_DEBUG(
        dbgs()
        << "LEV: Epilogue vectorization not supported with alias masking.\n");
    return nullptr;
  }

  // Not really a cost consideration, but check for unsupported cases here to
  // simplify the logic.
  if (!isCandidateForEpilogueVectorization(MainPlan)) {
    LLVM_DEBUG(dbgs() << "LEV: Unable to vectorize epilogue because the loop "
                         "is not a supported candidate.\n");
    return nullptr;
  }

  if (hasForcedEpilogueVF()) {
    if (estimateElementCount(EpilogueVectorizationForceVF,
                             Config.getVScaleForTuning()) >=
        IC * estimateElementCount(MainLoopVF, Config.getVScaleForTuning())) {
      // Note that the main loop leaves IC * MainLoopVF iterations iff a scalar
      // epilogue is required, but then the epilogue loop also requires a scalar
      // epilogue.
      LLVM_DEBUG(dbgs() << "LEV: Forced epilogue VF results in dead epilogue "
                           "vector loop, skipping vectorizing epilogue.\n");
      return nullptr;
    }

    LLVM_DEBUG(dbgs() << "LEV: Epilogue vectorization factor is forced.\n");
    if (hasPlanWithVF(EpilogueVectorizationForceVF)) {
      std::unique_ptr<VPlan> Clone(
          getPlanFor(EpilogueVectorizationForceVF).duplicate());
      Clone->setVF(EpilogueVectorizationForceVF);
      return Clone;
    }

    LLVM_DEBUG(dbgs() << "LEV: Epilogue vectorization forced factor is not "
                         "viable.\n");
    return nullptr;
  }

  if (OrigLoop->getHeader()->getParent()->hasOptSize()) {
    LLVM_DEBUG(
        dbgs() << "LEV: Epilogue vectorization skipped due to opt for size.\n");
    return nullptr;
  }

  if (!Config.isEpilogueVectorizationProfitable(MainLoopVF, IC)) {
    LLVM_DEBUG(dbgs() << "LEV: Epilogue vectorization is not profitable for "
                         "this loop\n");
    return nullptr;
  }

  MainLoopVF = MainPlan.getEffectiveVF(MainLoopVF);

  // If MainLoopVF = vscale x 2, and vscale is expected to be 4, then we know
  // the main loop handles 8 lanes per iteration. We could still benefit from
  // vectorizing the epilogue loop with VF=4.
  ElementCount EstimatedRuntimeVF = ElementCount::getFixed(
      estimateElementCount(MainLoopVF, Config.getVScaleForTuning()));

  Type *TCType = Legal->getWidestInductionType();
  const SCEV *RemainingIterations = nullptr;
  unsigned MaxTripCount = 0;
  const SCEV *TC = vputils::getSCEVExprForVPValue(MainPlan.getTripCount(), PSE);
  assert(!isa<SCEVCouldNotCompute>(TC) && "Trip count SCEV must be computable");
  const SCEV *KnownMinTC;
  bool ScalableTC = match(TC, m_scev_c_Mul(m_SCEV(KnownMinTC), m_SCEVVScale()));
  bool ScalableRemIter = false;
  ScalarEvolution &SE = *PSE.getSE();
  // Use versions of TC and VF in which both are either scalable or fixed.
  if (ScalableTC == MainLoopVF.isScalable()) {
    ScalableRemIter = ScalableTC;
    RemainingIterations =
        SE.getURemExpr(TC, SE.getElementCount(TCType, MainLoopVF * IC));
  } else if (ScalableTC) {
    const SCEV *EstimatedTC = SE.getMulExpr(
        KnownMinTC,
        SE.getConstant(TCType, Config.getVScaleForTuning().value_or(1)));
    RemainingIterations = SE.getURemExpr(
        EstimatedTC, SE.getElementCount(TCType, MainLoopVF * IC));
  } else
    RemainingIterations =
        SE.getURemExpr(TC, SE.getElementCount(TCType, EstimatedRuntimeVF * IC));

  // No iterations left to process in the epilogue.
  if (RemainingIterations->isZero())
    return nullptr;

  if (MainLoopVF.isFixed()) {
    MaxTripCount = MainLoopVF.getFixedValue() * IC - 1;
    if (SE.isKnownPredicate(CmpInst::ICMP_ULT, RemainingIterations,
                            SE.getConstant(TCType, MaxTripCount))) {
      MaxTripCount = SE.getUnsignedRangeMax(RemainingIterations).getZExtValue();
    }
    LLVM_DEBUG(dbgs() << "LEV: Maximum Trip Count for Epilogue: "
                      << MaxTripCount << "\n");
  }

  auto SkipVF = [&](const SCEV *VF, const SCEV *RemIter) -> bool {
    return SE.isKnownPredicate(CmpInst::ICMP_UGT, VF, RemIter);
  };
  VectorizationFactor Result = VectorizationFactor::Disabled();
  VPlan *BestPlan = nullptr;
  for (auto &NextVF : ProfitableVFs) {
    // The wider byte count speeds up the main loop. Keep its narrower
    // epilogue candidates so short inputs can still use the smaller VF.
    if (CM->WiderByteCountTableLoad &&
        ElementCount::isKnownLE(WiderByteCountVF, MainLoopVF) &&
        ElementCount::isKnownLE(WiderByteCountVF, NextVF.Width))
      continue;

    // Skip candidate VFs without a corresponding VPlan.
    if (!hasPlanWithVF(NextVF.Width))
      continue;

    VPlan &CurrentPlan = getPlanFor(NextVF.Width);
    ElementCount EffectiveVF = CurrentPlan.getEffectiveVF(NextVF.Width);
    // Skip fixed vector VFs > than the estimated runtime VF, or any VF > than
    // the VF of the main loop.
    if ((!EffectiveVF.isScalable() && MainLoopVF.isScalable() &&
         ElementCount::isKnownGT(EffectiveVF, EstimatedRuntimeVF)) ||
        ElementCount::isKnownGT(EffectiveVF, MainLoopVF))
      continue;

    // If EffectiveVF is greater than the number of remaining iterations, the
    // epilogue loop would be dead. Skip such factors. If the epilogue plan
    // also has narrowed interleave groups, use the effective VF since
    // the epilogue step will be reduced to its IC.
    // TODO: We should also consider comparing against a scalable
    // RemainingIterations when SCEV be able to evaluate non-canonical
    // vscale-based expressions.
    if (!ScalableRemIter) {
      // Handle the case where EffectiveVF and RemainingIterations are in
      // different numerical spaces.
      if (EffectiveVF.isScalable())
        EffectiveVF = ElementCount::getFixed(
            estimateElementCount(EffectiveVF, Config.getVScaleForTuning()));
      if (SkipVF(SE.getElementCount(TCType, EffectiveVF), RemainingIterations))
        continue;
    }

    if (Result.Width.isScalar() ||
        isMoreProfitable(NextVF, CurrentPlan, Result, *BestPlan, MaxTripCount,
                         !MainPlan.hasTailFolded(),
                         /*IsEpilogue*/ true)) {
      Result = NextVF;
      BestPlan = &CurrentPlan;
    }
  }

  if (!BestPlan)
    return nullptr;

  LLVM_DEBUG(dbgs() << "LEV: Vectorizing epilogue loop with VF = "
                    << Result.Width << "\n");
  std::unique_ptr<VPlan> Clone(BestPlan->duplicate());
  Clone->setVF(Result.Width);
  return Clone;
}

unsigned
LoopVectorizationPlanner::selectInterleaveCount(VPlan &Plan, ElementCount VF,
                                                InstructionCost LoopCost) {
  // -- The interleave heuristics --
  // We interleave the loop in order to expose ILP and reduce the loop overhead.
  // There are many micro-architectural considerations that we can't predict
  // at this level. For example, frontend pressure (on decode or fetch) due to
  // code size, or the number and capabilities of the execution ports.
  //
  // We use the following heuristics to select the interleave count:
  // 1. If the code has reductions, then we interleave to break the cross
  // iteration dependency.
  // 2. If the loop is really small, then we interleave to reduce the loop
  // overhead.
  // 3. We don't interleave if we think that we will spill registers to memory
  // due to the increased register pressure.

  // Do not interleave tail-folded loops, as the overhead of multiple
  // instructions to calculate the predicate is likely not beneficial.
  // If an epilogue is not allowed for any other reason, do not interleave.
  if (!CM->isEpilogueAllowed())
    return 1;

  if (any_of(Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis(),
             IsaPred<VPCurrentIterationPHIRecipe>)) {
    LLVM_DEBUG(dbgs() << "LV: Loop requires variable-length step. "
                         "Unroll factor forced to be 1.\n");
    return 1;
  }

  // We used the distance for the interleave count.
  if (!Legal->isSafeForAnyVectorWidth())
    return 1;

  // We don't attempt to perform interleaving for loops with uncountable early
  // exits because the VPInstruction::AnyOf code cannot currently handle
  // multiple parts.
  if (Plan.hasEarlyExit())
    return 1;

  // TODO: Conditional inductions don't support interleaving yet.
  if (hasConditionalInductionPhi(Plan))
    return 1;

  const bool HasReductions =
      any_of(Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis(),
             IsaPred<VPReductionPHIRecipe>);

  // FIXME: implement interleaving for FindLast transform correctly.
  if (hasFindLastReductionPhi(Plan))
    return 1;

  VPRegisterUsage R = calculateRegisterUsageForPlan(Plan, {VF}, TTI)[0];

  // If we did not calculate the cost for VF (because the user selected the VF)
  // then we calculate the cost of VF here.
  if (LoopCost == 0) {
    if (VF.isScalar())
      LoopCost = CM->expectedCost(VF);
    else
      LoopCost = cost(Plan, VF, &R);
    assert(LoopCost.isValid() && "Expected to have chosen a VF with valid cost");

    // Loop body is free and there is no need for interleaving.
    if (LoopCost == 0)
      return 1;
  }

  // We divide by these constants so assume that we have at least one
  // instruction that uses at least one register.
  for (auto &Pair : R.MaxLocalUsers) {
    Pair.second = std::max(Pair.second, 1U);
  }

  // We calculate the interleave count using the following formula.
  // Subtract the number of loop invariants from the number of available
  // registers. These registers are used by all of the interleaved instances.
  // Next, divide the remaining registers by the number of registers that is
  // required by the loop, in order to estimate how many parallel instances
  // fit without causing spills. All of this is rounded down if necessary to be
  // a power of two. We want power of two interleave count to simplify any
  // addressing operations or alignment considerations.
  // We also want power of two interleave counts to ensure that the induction
  // variable of the vector loop wraps to zero, when tail is folded by masking;
  // this currently happens when OptForSize, in which case IC is set to 1 above.
  unsigned IC = UINT_MAX;

  for (const auto &Pair : R.MaxLocalUsers) {
    unsigned TargetNumRegisters = TTI.getNumberOfRegisters(Pair.first);
    LLVM_DEBUG(dbgs() << "LV: The target has " << TargetNumRegisters
                      << " registers of "
                      << TTI.getRegisterClassName(Pair.first)
                      << " register class\n");
    TargetNumRegisters = (VF.isScalar() ? Opts.force_target_num_scalar_regs
                                        : Opts.force_target_num_vector_regs)
                             .value_or(TargetNumRegisters);
    unsigned MaxLocalUsers = Pair.second;
    unsigned LoopInvariantRegs = 0;
    if (R.LoopInvariantRegs.contains(Pair.first))
      LoopInvariantRegs = R.LoopInvariantRegs[Pair.first];

    unsigned TmpIC = llvm::bit_floor((TargetNumRegisters - LoopInvariantRegs) /
                                     MaxLocalUsers);
    // Don't count the induction variable as interleaved.
    if (Opts.enable_ind_var_reg_heur) {
      TmpIC = llvm::bit_floor((TargetNumRegisters - LoopInvariantRegs - 1) /
                              std::max(1U, (MaxLocalUsers - 1)));
    }

    IC = std::min(IC, TmpIC);
  }

  // Clamp the interleave ranges to reasonable counts.
  bool HasUnorderedReductions =
      HasReductions &&
      !any_of(make_isa_range<VPReductionPHIRecipe>(
                  Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis()),
              [](VPReductionPHIRecipe &RedR) { return RedR.isOrdered(); });
  unsigned MaxInterleaveCount =
      TTI.getMaxInterleaveFactor(VF, HasUnorderedReductions);
  LLVM_DEBUG(dbgs() << "LV: MaxInterleaveFactor for the target is "
                    << MaxInterleaveCount << "\n");

  // Check if the user has overridden the max.
  MaxInterleaveCount = (VF.isScalar() ? Opts.force_target_max_scalar_interleave
                                      : Opts.force_target_max_vector_interleave)
                           .value_or(MaxInterleaveCount);

  // A predicate count uses a scalar population count per vector part. Four
  // parts can result in SLP repacking these counts into a vector operation,
  // which can require several instructions on targets with cheaper scalar
  // population count support. Use one full vector or two half vectors per
  // iteration.
  if (CM->UseEfficientByteCount &&
      (VF == WiderByteCountVF || VF == FullByteCountVF) &&
      !Config.getHints().getInterleave() &&
      !Opts.force_target_max_vector_interleave.has_value() &&
      any_of(make_isa_range<VPReductionPHIRecipe>(
                 Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis()),
             [](const VPReductionPHIRecipe &Phi) {
               return Phi.isInLoop() && Phi.getRecurrenceKind() == RecurKind::Add;
             }))
    MaxInterleaveCount =
        std::min(MaxInterleaveCount, VF == FullByteCountVF ? 1u : 2u);

  // Try to get the exact trip count, or an estimate based on profiling data or
  // ConstantMax from PSE, failing that.
  auto BestKnownTC =
      getSmallBestKnownTC(Opts, PSE, OrigLoop,
                          /*CanUseConstantMax=*/true,
                          /*CanExcludeZeroTrips=*/CM->isEpilogueAllowed());

  // For fixed length VFs treat a scalable trip count as unknown.
  if (BestKnownTC && (BestKnownTC->isFixed() || VF.isScalable())) {
    // Re-evaluate trip counts and VFs to be in the same numerical space.
    unsigned AvailableTC =
        estimateElementCount(*BestKnownTC, Config.getVScaleForTuning());
    unsigned EstimatedVF =
        estimateElementCount(VF, Config.getVScaleForTuning());

    // At least one iteration must be scalar when this constraint holds. So the
    // maximum available iterations for interleaving is one less.
    if (Plan.requiresScalarEpilogue())
      --AvailableTC;

    unsigned InterleaveCountLB = bit_floor(std::max(
        1u, std::min(AvailableTC / (EstimatedVF * 2), MaxInterleaveCount)));

    if (getSmallConstantTripCount(PSE.getSE(), OrigLoop).isNonZero()) {
      // If the best known trip count is exact, we select between two
      // prospective ICs, where
      //
      // 1) the aggressive IC is capped by the trip count divided by VF
      // 2) the conservative IC is capped by the trip count divided by (VF * 2)
      //
      // The final IC is selected in a way that the epilogue loop trip count is
      // minimized while maximizing the IC itself, so that we either run the
      // vector loop at least once if it generates a small epilogue loop, or
      // else we run the vector loop at least twice.

      unsigned InterleaveCountUB = bit_floor(std::max(
          1u, std::min(AvailableTC / EstimatedVF, MaxInterleaveCount)));
      MaxInterleaveCount = InterleaveCountLB;

      if (InterleaveCountUB != InterleaveCountLB) {
        unsigned TailTripCountUB =
            (AvailableTC % (EstimatedVF * InterleaveCountUB));
        unsigned TailTripCountLB =
            (AvailableTC % (EstimatedVF * InterleaveCountLB));
        // If both produce same scalar tail, maximize the IC to do the same work
        // in fewer vector loop iterations
        if (TailTripCountUB == TailTripCountLB)
          MaxInterleaveCount = InterleaveCountUB;
      }
    } else {
      // If trip count is an estimated compile time constant, limit the
      // IC to be capped by the trip count divided by VF * 2, such that the
      // vector loop runs at least twice to make interleaving seem profitable
      // when there is an epilogue loop present. Since exact Trip count is not
      // known we choose to be conservative in our IC estimate.
      MaxInterleaveCount = InterleaveCountLB;
    }
  }

  assert(MaxInterleaveCount > 0 &&
         "Maximum interleave count must be greater than 0");

  // Clamp the calculated IC to be between the 1 and the max interleave count
  // that the target and trip count allows.
  if (IC > MaxInterleaveCount)
    IC = MaxInterleaveCount;
  else
    // Make sure IC is greater than 0.
    IC = std::max(1u, IC);

  assert(IC > 0 && "Interleave count must be greater than 0.");

  // FIXME: VF is required to be a vector only because there are several recipes
  // whose computeCost function asserts that the VF is a vector.
  if (Opts.enable_interleave_to_reduce_stalls && VF.isVector()) {
    LLVM_DEBUG(dbgs() << "LV: Interleaving to reduce stall cycles due to "
                         "instruction latency.\n");
    // Interleaving a replicator region means we get extra copies of the blocks
    // in the region. Vector values used in those blocks are expected to later
    // be sunk to just before them, negating any reduction in stalls. Therefore
    // there's no gain to be had from interleaving.
    if (hasReplicatorRegion(Plan)) {
      LLVM_DEBUG(dbgs() << "LV: Not interleaving due to replicator region.\n");
      return 1;
    }
    VPCostContext LatencyCtx(*TLI, Plan, *CM, Config,
                             /*ReusePrintingSlotTracker=*/true);
    LatencyCtx.CostKind = TTI::TCK_Latency;
    VPCostContext ThroughputCtx(*TLI, Plan, *CM, Config,
                                /*ReusePrintingSlotTracker=*/true);
    ThroughputCtx.CostKind = TTI::TCK_RecipThroughput;
    // Find the largest interleave count that will help with reducing stalls.
    unsigned StallsIC = 1;
    for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
             vp_depth_first_shallow(Plan.getVectorLoopRegion()->getEntry()))) {
      for (VPRecipeBase &R : *VPBB) {
        // Assuming that each value will be needed as soon as it's generated the
        // number of stall cycles is one less than the latency.
        InstructionCost StallCycles = R.cost(VF, LatencyCtx) - 1;
        if (Opts.force_target_load_latency > 0 && R.mayReadFromMemory())
          StallCycles = Opts.force_target_load_latency - 1;
        // Each interleaving above 1 will reduce the stalls by RecipThroughput,
        // so pick the interleaving that will reduce stalls to zero.
        InstructionCost RecipThroughput = R.cost(VF, ThroughputCtx);
        if (StallCycles.isValid() && RecipThroughput.isValid() &&
            StallCycles > 0 && RecipThroughput > 0) {
          InstructionCost ModifiedCycles = (StallCycles / RecipThroughput) + 1;
          unsigned ThisIC = bit_floor<uint64_t>(ModifiedCycles.getValue());
          StallsIC = std::max(StallsIC, ThisIC);
        }
      }
    }
    if (StallsIC <= 1) {
      LLVM_DEBUG(
          dbgs() << "LV: Not interleaving as it wouldn't reduce stalls.\n");
      return 1;
    }
    IC = std::min(IC, StallsIC);
    return IC;
  }

  // Interleave if we vectorized this loop and there is a reduction that could
  // benefit from interleaving.
  if (VF.isVector() && HasReductions) {
    LLVM_DEBUG(dbgs() << "LV: Interleaving because of reductions.\n");
    return IC;
  }

  // For any scalar loop that either requires runtime checks or tail-folding we
  // are better off leaving this to the unroller. Note that if we've already
  // vectorized the loop we will have done the runtime check and so interleaving
  // won't require further checks.
  bool ScalarInterleavingRequiresPredication =
      (VF.isScalar() && any_of(OrigLoop->blocks(), [this](BasicBlock *BB) {
         return Legal->blockNeedsPredication(BB);
       }));
  bool ScalarInterleavingRequiresRuntimePointerCheck =
      (VF.isScalar() && Legal->getRuntimePointerChecking()->Need);

  // We want to interleave small loops in order to reduce the loop overhead and
  // potentially expose ILP opportunities.
  LLVM_DEBUG(dbgs() << "LV: Loop cost is " << LoopCost << '\n'
                    << "LV: IC is " << IC << '\n'
                    << "LV: VF is " << VF << '\n');
  const bool AggressivelyInterleave =
      TTI.enableAggressiveInterleaving(HasReductions);
  if (!ScalarInterleavingRequiresRuntimePointerCheck &&
      !ScalarInterleavingRequiresPredication &&
      LoopCost < Opts.small_loop_cost) {
    // We assume that the cost overhead is 1 and we use the cost model
    // to estimate the cost of the loop and interleave until the cost of the
    // loop overhead is about 5% of the cost of the loop.
    InstructionCost NumLoops = InstructionCost(Opts.small_loop_cost) / LoopCost;
    unsigned SmallIC =
        std::min(IC, (unsigned)llvm::bit_floor<uint64_t>(NumLoops.getValue()));

    // Interleave until store/load ports (estimated by max interleave count) are
    // saturated.
    unsigned NumStores = 0;
    unsigned NumLoads = 0;
    for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
             vp_depth_first_deep(Plan.getVectorLoopRegion()->getEntry()))) {
      for (VPRecipeBase &R : *VPBB) {
        if (isa<VPWidenLoadRecipe, VPWidenLoadEVLRecipe>(&R)) {
          NumLoads++;
          continue;
        }
        if (isa<VPWidenStoreRecipe, VPWidenStoreEVLRecipe>(&R)) {
          NumStores++;
          continue;
        }

        if (auto *InterleaveR = dyn_cast<VPInterleaveRecipe>(&R)) {
          if (unsigned StoreOps = InterleaveR->getNumStoreOperands())
            NumStores += StoreOps;
          else
            NumLoads += InterleaveR->getNumDefinedValues();
          continue;
        }
        if (auto *RepR = dyn_cast<VPReplicateRecipe>(&R)) {
          NumLoads += isa<LoadInst>(RepR->getUnderlyingInstr());
          NumStores += isa<StoreInst>(RepR->getUnderlyingInstr());
          continue;
        }
        if (isa<VPHistogramRecipe>(&R)) {
          NumLoads++;
          NumStores++;
          continue;
        }
      }
    }
    unsigned StoresIC = IC / (NumStores ? NumStores : 1);
    unsigned LoadsIC = IC / (NumLoads ? NumLoads : 1);

    // There is little point in interleaving for reductions containing selects
    // and compares when VF=1 since it may just create more overhead than it's
    // worth for loops with small trip counts. This is because we still have to
    // do the final reduction after the loop.
    bool HasSelectCmpReductions =
        HasReductions &&
        any_of(make_isa_range<VPReductionPHIRecipe>(
                   Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis()),
               [](VPReductionPHIRecipe &RedR) {
                 return RecurrenceDescriptor::isAnyOfRecurrenceKind(
                            RedR.getRecurrenceKind()) ||
                        RecurrenceDescriptor::isFindIVRecurrenceKind(
                            RedR.getRecurrenceKind());
               });
    if (HasSelectCmpReductions) {
      LLVM_DEBUG(dbgs() << "LV: Not interleaving select-cmp reductions.\n");
      return 1;
    }

    // If we have a scalar reduction (vector reductions are already dealt with
    // by this point), we can increase the critical path length if the loop
    // we're interleaving is inside another loop. For tree-wise reductions
    // set the limit to 2, and for ordered reductions it's best to disable
    // interleaving entirely.
    if (HasReductions && OrigLoop->getLoopDepth() > 1) {
      bool HasOrderedReductions =
          any_of(make_isa_range<VPReductionPHIRecipe>(
                     Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis()),
                 [](VPReductionPHIRecipe &RedR) { return RedR.isOrdered(); });
      if (HasOrderedReductions) {
        LLVM_DEBUG(
            dbgs() << "LV: Not interleaving scalar ordered reductions.\n");
        return 1;
      }

      unsigned F = Opts.max_nested_scalar_reduction_interleave;
      SmallIC = std::min(SmallIC, F);
      StoresIC = std::min(StoresIC, F);
      LoadsIC = std::min(LoadsIC, F);
    }

    if (Opts.enable_loadstore_runtime_interleave &&
        std::max(StoresIC, LoadsIC) > SmallIC) {
      LLVM_DEBUG(
          dbgs() << "LV: Interleaving to saturate store or load ports.\n");
      return std::max(StoresIC, LoadsIC);
    }

    // If there are scalar reductions and TTI has enabled aggressive
    // interleaving for reductions, we will interleave to expose ILP.
    if (VF.isScalar() && AggressivelyInterleave) {
      LLVM_DEBUG(dbgs() << "LV: Interleaving to expose ILP.\n");
      // Interleave no less than SmallIC but not as aggressive as the normal IC
      // to satisfy the rare situation when resources are too limited.
      return std::max(IC / 2, SmallIC);
    }

    LLVM_DEBUG(dbgs() << "LV: Interleaving to reduce branch cost.\n");
    return SmallIC;
  }

  // Interleave if this is a large loop (small loops are already dealt with by
  // this point) that could benefit from interleaving.
  if (AggressivelyInterleave) {
    LLVM_DEBUG(dbgs() << "LV: Interleaving to expose ILP.\n");
    return IC;
  }

  LLVM_DEBUG(dbgs() << "LV: Not Interleaving.\n");
  return 1;
}

bool LoopVectorizationCostModel::useEmulatedMaskMemRefHack(
    Instruction *I, ElementCount VF) const {
  // TODO: Cost model for emulated masked load/store is completely
  // broken. This hack guides the cost model to use an artificially
  // high enough value to practically disable vectorization with such
  // operations, except where previously deployed legality hack allowed
  // using very low cost values. This is to avoid regressions coming simply
  // from moving "masked load/store" check from legality to cost model.
  // Masked Load/Gather emulation was previously never allowed.
  // Limited number of Masked Store/Scatter emulation was allowed.
  assert((isPredicatedInst(I)) &&
         "Expecting a scalar emulated instruction");
  return isa<LoadInst>(I) ||
         (isa<StoreInst>(I) && NumPredStores > Opts.vectorize_num_stores_pred);
}

void LoopVectorizationCostModel::collectInstsToScalarize(ElementCount VF) {
  assert(VF.isVector() && "Expected VF >= 2");
  assert(!InstsToScalarize.contains(VF) &&
         !PredicatedBBsAfterVectorization.contains(VF) &&
         "Routine expected to be called once per VF");

  // Initialize a mapping for VF in InstsToScalalarize. If we find that it's
  // not profitable to scalarize any instructions, the presence of VF in the
  // map will indicate that we've analyzed it already.
  ScalarCostsTy &ScalarCostsVF = InstsToScalarize[VF];

  // Find all the instructions that are scalar with predication in the loop and
  // determine if it would be better to not if-convert the blocks they are in.
  // If so, we also record the instructions to scalarize.
  for (BasicBlock *BB : TheLoop->blocks()) {
    if (!blockNeedsPredicationForAnyReason(BB))
      continue;
    for (Instruction &I : *BB)
      if (isScalarWithPredication(&I, VF)) {
        ScalarCostsTy ScalarCosts;
        // Do not apply discount logic for:
        // 1. Scalars after vectorization, as there will only be a single copy
        // of the instruction.
        // 2. Scalable VF, as that would lead to invalid scalarization costs.
        // 3. Emulated masked memrefs, if a hacked cost is needed.
        // 4. Compressed loads/stores (which do not support scalarization)
        if (!isScalarAfterVectorization(&I, VF) && !VF.isScalable() &&
            !useEmulatedMaskMemRefHack(&I, VF) &&
            !Legal->isCompressedLoadOrStore(&I) &&
            computePredInstDiscount(&I, ScalarCosts, VF) >= 0) {
          for (const auto &[I, IC] : ScalarCosts)
            ScalarCostsVF.insert({I, IC});
        }
        // Remember that BB will remain after vectorization.
        PredicatedBBsAfterVectorization[VF].insert(BB);
        for (auto *Pred : predecessors(BB)) {
          if (Pred->getSingleSuccessor() == BB)
            PredicatedBBsAfterVectorization[VF].insert(Pred);
        }
      }
  }
}

InstructionCost LoopVectorizationCostModel::computePredInstDiscount(
    Instruction *PredInst, ScalarCostsTy &ScalarCosts, ElementCount VF) {
  assert(!isUniformAfterVectorization(PredInst, VF) &&
         "Instruction marked uniform-after-vectorization will be predicated");

  // Initialize the discount to zero, meaning that the scalar version and the
  // vector version cost the same.
  InstructionCost Discount = 0;

  // Holds instructions to analyze. The instructions we visit are mapped in
  // ScalarCosts. Those instructions are the ones that would be scalarized if
  // we find that the scalar version costs less.
  SmallVector<Instruction *, 8> Worklist;

  // Returns true if the given instruction can be scalarized.
  auto CanBeScalarized = [&](Instruction *I) -> bool {
    // We only attempt to scalarize instructions forming a single-use chain
    // from the original predicated block that would otherwise be vectorized.
    // Although not strictly necessary, we give up on instructions we know will
    // already be scalar to avoid traversing chains that are unlikely to be
    // beneficial.
    if (!I->hasOneUse() || PredInst->getParent() != I->getParent() ||
        isScalarAfterVectorization(I, VF))
      return false;

    // If the instruction is scalar with predication, it will be analyzed
    // separately. We ignore it within the context of PredInst.
    if (isScalarWithPredication(I, VF))
      return false;

    // Don't scalarize accesses already decided to be widened or interleaved,
    // e.g. masked loads.
    if (is_contained({CM_Widen, CM_Widen_Reverse, CM_Interleave},
                     getWideningDecision(I, VF)))
      return false;

    // If any of the instruction's operands are uniform after vectorization,
    // the instruction cannot be scalarized.
    //
    // We assume we will only emit a value for lane zero of an instruction
    // marked uniform after vectorization, rather than VF identical values.
    // Thus, if we scalarize an instruction that uses a uniform, we would
    // create uses of values corresponding to the lanes we aren't emitting code
    // for. This behavior can be changed by allowing getScalarValue to clone
    // the lane zero values for uniforms rather than asserting.
    for (Use &U : I->operands())
      if (auto *J = dyn_cast<Instruction>(U.get()))
        if (isUniformAfterVectorization(J, VF))
          return false;

    // Otherwise, we can scalarize the instruction.
    return true;
  };

  // Compute the expected cost discount from scalarizing the entire expression
  // feeding the predicated instruction. We currently only consider expressions
  // that are single-use instruction chains.
  Worklist.push_back(PredInst);
  while (!Worklist.empty()) {
    Instruction *I = Worklist.pop_back_val();

    // If we've already analyzed the instruction, there's nothing to do.
    if (ScalarCosts.contains(I))
      continue;

    // Cannot scalarize fixed-order recurrence phis at the moment.
    if (isa<PHINode>(I) && Legal->isFixedOrderRecurrence(cast<PHINode>(I)))
      continue;

    // Compute the cost of the vector instruction. Note that this cost already
    // includes the scalarization overhead of the predicated instruction.
    InstructionCost VectorCost = getInstructionCost(I, VF);

    // Compute the cost of the scalarized instruction. This cost is the cost of
    // the instruction as if it wasn't if-converted and instead remained in the
    // predicated block. We will scale this cost by block probability after
    // computing the scalarization overhead.
    InstructionCost ScalarCost =
        VF.getFixedValue() * getInstructionCost(I, ElementCount::getFixed(1));

    // Compute the scalarization overhead of needed insertelement instructions
    // and phi nodes.
    if (isScalarWithPredication(I, VF) && !I->getType()->isVoidTy()) {
      Type *WideTy = toVectorizedTy(I->getType(), VF);
      for (Type *VectorTy : getContainedTypes(WideTy)) {
        ScalarCost += TTI.getScalarizationOverhead(
            cast<VectorType>(VectorTy), APInt::getAllOnes(VF.getFixedValue()),
            /*Insert=*/true,
            /*Extract=*/false, Config.CostKind);
      }
      ScalarCost += VF.getFixedValue() *
                    TTI.getCFInstrCost(Instruction::PHI, Config.CostKind);
    }

    // Compute the scalarization overhead of needed extractelement
    // instructions. For each of the instruction's operands, if the operand can
    // be scalarized, add it to the worklist; otherwise, account for the
    // overhead.
    for (Use &U : I->operands())
      if (auto *J = dyn_cast<Instruction>(U.get())) {
        assert(canVectorizeTy(J->getType()) &&
               "Instruction has non-scalar type");
        if (CanBeScalarized(J))
          Worklist.push_back(J);
        else if (needsExtract(J, VF)) {
          Type *WideTy = toVectorizedTy(J->getType(), VF);
          for (Type *VectorTy : getContainedTypes(WideTy)) {
            ScalarCost += TTI.getScalarizationOverhead(
                cast<VectorType>(VectorTy),
                APInt::getAllOnes(VF.getFixedValue()), /*Insert*/ false,
                /*Extract*/ true, Config.CostKind);
          }
        }
      }

    // Scale the total scalar cost by block probability.
    ScalarCost /= getPredBlockCostDivisor(Config.CostKind, I->getParent());

    // Compute the discount. A non-negative discount means the vector version
    // of the instruction costs more, and scalarizing would be beneficial.
    Discount += VectorCost - ScalarCost;
    ScalarCosts[I] = ScalarCost;
  }

  return Discount;
}

InstructionCost LoopVectorizationCostModel::expectedCost(ElementCount VF) {
  InstructionCost Cost;
  assert(VF.isScalar() && "must only be called for scalar VFs");

  // For each block.
  for (BasicBlock *BB : TheLoop->blocks()) {
    InstructionCost BlockCost;

    // For each instruction in the old loop.
    for (Instruction &I : *BB) {
      // Skip ignored values.
      if (ValuesToIgnore.count(&I) ||
          (VF.isVector() && VecValuesToIgnore.count(&I)))
        continue;

      InstructionCost C = getInstructionCost(&I, VF);

      // Check if we should override the cost.
      if (C.isValid() && Opts.force_target_instruction_cost)
        C = InstructionCost(*Opts.force_target_instruction_cost);

      BlockCost += C;
      LLVM_DEBUG(dbgs() << "LV: Found an estimated cost of " << C << " for VF "
                        << VF << " For instruction: " << I << '\n');
    }

    // In the scalar loop, we may not always execute the predicated block, if it
    // is an if-else block. Thus, scale the block's cost by the probability of
    // executing it. getPredBlockCostDivisor will return 1 for blocks that are
    // only predicated by the header mask when folding the tail.
    Cost += BlockCost / getPredBlockCostDivisor(Config.CostKind, BB);
  }

  return Cost;
}

/// Gets the address access SCEV for Ptr, if it should be used for cost modeling
/// according to isAddressSCEVForCost.
///
/// This SCEV can be sent to the Target in order to estimate the address
/// calculation cost.
static const SCEV *getAddressAccessSCEV(
              Value *Ptr,
              PredicatedScalarEvolution &PSE,
              const Loop *TheLoop) {
  const SCEV *Addr = PSE.getSCEV(Ptr);
  return vputils::isAddressSCEVForCost(Addr, *PSE.getSE(), TheLoop) ? Addr
                                                                    : nullptr;
}

InstructionCost
LoopVectorizationCostModel::getMemInstScalarizationCost(Instruction *I,
                                                        ElementCount VF) {
  assert(VF.isVector() &&
         "Scalarization cost of instruction implies vectorization.");
  if (VF.isScalable())
    return InstructionCost::getInvalid();

  Type *ValTy = getLoadStoreType(I);
  auto *SE = PSE.getSE();

  unsigned AS = getLoadStoreAddressSpace(I);
  Value *Ptr = getLoadStorePointerOperand(I);
  Type *PtrTy = toVectorTy(Ptr->getType(), VF);
  // NOTE: PtrTy is a vector to signal `TTI::getAddressComputationCost`
  //       that it is being called from this specific place.

  // Figure out whether the access is strided and get the stride value
  // if it's known in compile time
  const SCEV *PtrSCEV = getAddressAccessSCEV(Ptr, PSE, TheLoop);

  // Get the cost of the scalar memory instruction and address computation.
  InstructionCost Cost =
      VF.getFixedValue() *
      TTI.getAddressComputationCost(PtrTy, SE, PtrSCEV, Config.CostKind);

  // Don't pass *I here, since it is scalar but will actually be part of a
  // vectorized loop where the user of it is a vectorized instruction.
  const Align Alignment = getLoadStoreAlignment(I);
  TTI::OperandValueInfo OpInfo = TTI::getOperandInfo(I->getOperand(0));
  Cost += VF.getFixedValue() *
          TTI.getMemoryOpCost(I->getOpcode(), ValTy->getScalarType(), Alignment,
                              AS, Config.CostKind, OpInfo);

  // Get the overhead of the extractelement and insertelement instructions
  // we might create due to scalarization.
  Cost += getScalarizationOverhead(I, VF);

  // If we have a predicated load/store, it will need extra i1 extracts and
  // conditional branches, but may not be executed for each vector lane. Scale
  // the cost by the probability of executing the predicated block.
  if (isPredicatedInst(I)) {
    Cost /= getPredBlockCostDivisor(Config.CostKind, I->getParent());

    // Add the cost of an i1 extract and a branch
    auto *VecI1Ty =
        VectorType::get(IntegerType::getInt1Ty(ValTy->getContext()), VF);
    Cost += TTI.getScalarizationOverhead(
        VecI1Ty, APInt::getAllOnes(VF.getFixedValue()),
        /*Insert=*/false, /*Extract=*/true, Config.CostKind);
    Cost += TTI.getCFInstrCost(Instruction::CondBr, Config.CostKind);

    if (useEmulatedMaskMemRefHack(I, VF))
      // Artificially setting to a high enough value to practically disable
      // vectorization with such operations.
      Cost = 3000000;
  }

  return Cost;
}

InstructionCost LoopVectorizationCostModel::getConsecutiveMemOpCost(
    Instruction *I, ElementCount VF, InstWidening Kind) {
  assert((Kind == CM_Widen || Kind == CM_Widen_Reverse) &&
         "Expected a consecutive widening decision");
  Type *ValTy = getLoadStoreType(I);
  auto *VectorTy = cast<VectorType>(toVectorTy(ValTy, VF));
  unsigned AS = getLoadStoreAddressSpace(I);

  const Align Alignment = getLoadStoreAlignment(I);
  InstructionCost Cost = 0;
  if (isMaskRequired(I)) {
    Intrinsic::ID LoadIID = Intrinsic::masked_load;
    Intrinsic::ID StoreIID = Intrinsic::masked_store;
    if (Legal->isCompressedLoadOrStore(I)) {
      LoadIID = Intrinsic::masked_expandload;
      StoreIID = Intrinsic::masked_compressstore;
    }

    unsigned IID = I->getOpcode() == Instruction::Load ? LoadIID : StoreIID;
    Cost += TTI.getMemIntrinsicInstrCost(
        MemIntrinsicCostAttributes(IID, VectorTy, Alignment, AS),
        Config.CostKind);
  } else {
    TTI::OperandValueInfo OpInfo = TTI::getOperandInfo(I->getOperand(0));
    Cost += TTI.getMemoryOpCost(I->getOpcode(), VectorTy, Alignment, AS,
                                Config.CostKind, OpInfo, I);
  }

  if (Kind == CM_Widen_Reverse)
    Cost += TTI.getShuffleCost(TargetTransformInfo::SK_Reverse, VectorTy,
                               VectorTy, Config.CostKind, {}, 0);
  return Cost;
}

InstructionCost
LoopVectorizationCostModel::getUniformMemOpCost(Instruction *I,
                                                ElementCount VF) const {
  assert(isUniformMemOp(*I, VF));

  Type *ValTy = getLoadStoreType(I);
  Type *PtrTy = getLoadStorePointerOperand(I)->getType();
  auto *VectorTy = cast<VectorType>(toVectorTy(ValTy, VF));
  const Align Alignment = getLoadStoreAlignment(I);
  unsigned AS = getLoadStoreAddressSpace(I);
  if (isa<LoadInst>(I)) {
    return TTI.getAddressComputationCost(PtrTy, nullptr, nullptr,
                                         Config.CostKind) +
           TTI.getMemoryOpCost(Instruction::Load, ValTy, Alignment, AS,
                               Config.CostKind) +
           TTI.getShuffleCost(TargetTransformInfo::SK_Broadcast, VectorTy,
                              VectorTy, Config.CostKind);
  }
  StoreInst *SI = cast<StoreInst>(I);

  bool IsLoopInvariantStoreValue = Legal->isInvariant(SI->getValueOperand());
  // TODO: We have existing tests that request the cost of extracting element
  // VF.getKnownMinValue() - 1 from a scalable vector. This does not represent
  // the actual generated code, which involves extracting the last element of
  // a scalable vector where the lane to extract is unknown at compile time.
  InstructionCost Cost =
      TTI.getAddressComputationCost(PtrTy, nullptr, nullptr, Config.CostKind) +
      TTI.getMemoryOpCost(Instruction::Store, ValTy, Alignment, AS,
                          Config.CostKind);
  if (!IsLoopInvariantStoreValue)
    Cost += TTI.getIndexedVectorInstrCostFromEnd(Instruction::ExtractElement,
                                                 VectorTy, Config.CostKind, 0);
  return Cost;
}

InstructionCost
LoopVectorizationCostModel::getGatherScatterCost(Instruction *I,
                                                 ElementCount VF) const {
  Type *ValTy = getLoadStoreType(I);
  auto *VectorTy = cast<VectorType>(toVectorTy(ValTy, VF));
  const Align Alignment = getLoadStoreAlignment(I);
  Value *Ptr = getLoadStorePointerOperand(I);
  Type *PtrTy = Ptr->getType();

  if (!isUniform(Ptr, VF))
    PtrTy = toVectorTy(PtrTy, VF);

  unsigned IID = I->getOpcode() == Instruction::Load
                     ? Intrinsic::masked_gather
                     : Intrinsic::masked_scatter;
  return TTI.getAddressComputationCost(PtrTy, nullptr, nullptr,
                                       Config.CostKind) +
         TTI.getMemIntrinsicInstrCost(
             MemIntrinsicCostAttributes(IID, VectorTy, Ptr, isMaskRequired(I),
                                        Alignment, I),
             Config.CostKind);
}

InstructionCost
LoopVectorizationCostModel::getInterleaveGroupCost(Instruction *I,
                                                   ElementCount VF) const {
  const auto *Group = getInterleavedAccessGroup(I);
  assert(Group && "Fail to get an interleaved access group.");

  Instruction *InsertPos = Group->getInsertPos();
  Type *ValTy = getLoadStoreType(InsertPos);
  auto *VectorTy = cast<VectorType>(toVectorTy(ValTy, VF));
  unsigned AS = getLoadStoreAddressSpace(InsertPos);

  unsigned InterleaveFactor = Group->getFactor();
  auto *WideVecTy = VectorType::get(ValTy, VF * InterleaveFactor);

  // Holds the indices of existing members in the interleaved group.
  SmallVector<unsigned, 4> Indices;
  for (unsigned IF = 0; IF < InterleaveFactor; IF++)
    if (Group->getMember(IF))
      Indices.push_back(IF);

  // Calculate the cost of the whole interleaved group.
  bool UseMaskForGaps =
      (Group->requiresScalarEpilogue() && !isEpilogueAllowed()) ||
      (isa<StoreInst>(I) && !Group->isFull());
  InstructionCost Cost = TTI.getInterleavedMemoryOpCost(
      InsertPos->getOpcode(), WideVecTy, Group->getFactor(), Indices,
      Group->getAlign(), AS, Config.CostKind, isMaskRequired(I),
      UseMaskForGaps);

  if (Group->isReverse()) {
    // TODO: Add support for reversed masked interleaved access.
    assert(!isMaskRequired(I) &&
           "Reverse masked interleaved access not supported.");
    Cost += Group->getNumMembers() *
            TTI.getShuffleCost(TargetTransformInfo::SK_Reverse, VectorTy,
                               VectorTy, Config.CostKind, {}, 0);
  }
  return Cost;
}

InstructionCost
LoopVectorizationCostModel::getMemoryInstructionCost(Instruction *I,
                                                     ElementCount VF) {
  // Calculate scalar cost only. Vectorization cost should be ready at this
  // moment.
  if (VF.isScalar()) {
    Type *ValTy = getLoadStoreType(I);
    Type *PtrTy = getLoadStorePointerOperand(I)->getType();
    const Align Alignment = getLoadStoreAlignment(I);
    unsigned AS = getLoadStoreAddressSpace(I);

    TTI::OperandValueInfo OpInfo = TTI::getOperandInfo(I->getOperand(0));
    return TTI.getAddressComputationCost(PtrTy, nullptr, nullptr,
                                         Config.CostKind) +
           TTI.getMemoryOpCost(I->getOpcode(), ValTy, Alignment, AS,
                               Config.CostKind, OpInfo, I);
  }
  return getWideningCost(I, VF);
}

InstructionCost
LoopVectorizationCostModel::getScalarizationOverhead(Instruction *I,
                                                     ElementCount VF) const {

  // There is no mechanism yet to create a scalable scalarization loop,
  // so this is currently Invalid.
  if (VF.isScalable())
    return InstructionCost::getInvalid();

  if (VF.isScalar())
    return 0;

  InstructionCost Cost = 0;
  Type *RetTy = toVectorizedTy(I->getType(), VF);
  if (!RetTy->isVoidTy() &&
      (!isa<LoadInst>(I) || !TTI.supportsEfficientVectorElementLoadStore())) {

    TTI::VectorInstrContext VIC = TTI::VectorInstrContext::None;
    if (isa<LoadInst>(I))
      VIC = TTI::VectorInstrContext::Load;
    else if (isa<StoreInst>(I))
      VIC = TTI::VectorInstrContext::Store;

    for (Type *VectorTy : getContainedTypes(RetTy)) {
      Cost += TTI.getScalarizationOverhead(
          cast<VectorType>(VectorTy), APInt::getAllOnes(VF.getFixedValue()),
          /*Insert=*/true, /*Extract=*/false, Config.CostKind,
          /*ForPoisonSrc=*/true, {}, VIC);
    }
  }

  // Some targets keep addresses scalar.
  if (isa<LoadInst>(I) && !TTI.prefersVectorizedAddressing())
    return Cost;

  // Some targets support efficient element stores.
  if (isa<StoreInst>(I) && TTI.supportsEfficientVectorElementLoadStore())
    return Cost;

  // Collect operands to consider.
  CallInst *CI = dyn_cast<CallInst>(I);
  Instruction::op_range Ops = CI ? CI->args() : I->operands();

  // Skip operands that do not require extraction/scalarization and do not incur
  // any overhead.
  SmallVector<Type *> Tys;
  SmallPtrSet<Value *, 4> SeenOps;
  for (Value *Op : Ops)
    if (needsExtract(Op, VF) && SeenOps.insert(Op).second)
      Tys.push_back(maybeVectorizeType(Op->getType(), VF));

  TTI::VectorInstrContext OperandVIC = isa<StoreInst>(I)
                                           ? TTI::VectorInstrContext::Store
                                           : TTI::VectorInstrContext::None;
  return Cost +
         TTI.getOperandsScalarizationOverhead(Tys, Config.CostKind, OperandVIC);
}

void LoopVectorizationCostModel::setCostBasedWideningDecision(ElementCount VF) {
  if (VF.isScalar())
    return;

  // TODO: We should generate better code and update the cost model for
  // predicated uniform stores. Today they are treated as any other
  // predicated store (see added test cases in
  // invariant-store-vectorization.ll).
  NumPredStores = 0;
  for (BasicBlock *BB : TheLoop->blocks())
    for (Instruction &I : *BB)
      if (isa<StoreInst>(&I) && isScalarWithPredication(&I, VF))
        ++NumPredStores;

  for (BasicBlock *BB : TheLoop->blocks()) {
    // For each instruction in the old loop.
    for (Instruction &I : *BB) {
      Value *Ptr = getLoadStorePointerOperand(&I);

      // Ignore if no pointer found or a widening decision has already been
      // made.
      if (!Ptr || (getWideningDecision(&I, VF) != CM_Unknown))
        continue;

      LLVM_DEBUG(dbgs() << "LV: Memory widening: calculating best strategy for "
                        << I << '\n');
      if (isUniformMemOp(I, VF)) {
        const InstructionCost GatherScatterCost =
            isLegalGatherOrScatter(&I, VF) ? getGatherScatterCost(&I, VF)
                                           : InstructionCost::getInvalid();

        // When folding the tail with scalable VFs, stores with an uniform
        // address can only be scalarized to a single-scalar store, if they
        // store an invariant value. Loads and unpredicated stores can always be
        // scalarized to a single-scalar op.
        // FIXME: This cost is a significant under-estimate for tail folded
        // memory ops.
        auto *SI = dyn_cast<StoreInst>(&I);
        bool IsIllegalToScalarize =
            SI && foldTailByMasking() && VF.isScalable() &&
            !TheLoop->isLoopInvariant(SI->getValueOperand());

        const InstructionCost ScalarizationCost =
            IsIllegalToScalarize ? InstructionCost::getInvalid()
                                 : getUniformMemOpCost(&I, VF);

        // Choose better solution for the current VF,  Note that Invalid
        // costs compare as maximumal large.  If both are invalid, we get
        // scalable invalid which signals a failure and a vectorization abort.
        LLVM_DEBUG(dbgs() << "LV: Memory widening: uniform memory op has "
                             "GatherScatterCost =  "
                          << GatherScatterCost << ", ScalarizationCost = "
                          << ScalarizationCost << '\n');
        if (GatherScatterCost < ScalarizationCost)
          setWideningDecision(&I, VF, CM_GatherScatter, GatherScatterCost);
        else
          setWideningDecision(&I, VF, CM_Scalarize, ScalarizationCost);
        continue;
      }

      // We assume that widening is the best solution when possible.
      if (std::optional<InstWidening> Decision =
              memoryInstructionCanBeWidened(&I, VF)) {
        InstructionCost WidenCost = getConsecutiveMemOpCost(&I, VF, *Decision);
        LLVM_DEBUG(
            dbgs() << "LV: Memory widening: can be widened normally with cost "
                   << WidenCost << '\n');
        setWideningDecision(&I, VF, *Decision, WidenCost);
        continue;
      }

      assert(!Legal->isCompressedLoadOrStore(&I) &&
             "compressed loads/stores should be handled in "
             "memoryInstructionCanBeWidened");

      // Choose between Interleaving, Gather/Scatter or Scalarization.
      InstructionCost InterleaveCost = InstructionCost::getInvalid();
      unsigned NumAccesses = 1;
      if (isAccessInterleaved(&I)) {
        const auto *Group = getInterleavedAccessGroup(&I);
        assert(Group && "Fail to get an interleaved access group.");

        NumAccesses = Group->getNumMembers();
        if (interleavedAccessCanBeWidened(&I, VF))
          InterleaveCost = getInterleaveGroupCost(&I, VF);
      }

      InstructionCost GatherScatterCost =
          isLegalGatherOrScatter(&I, VF)
              ? getGatherScatterCost(&I, VF) * NumAccesses
              : InstructionCost::getInvalid();

      InstructionCost ScalarizationCost =
          getMemInstScalarizationCost(&I, VF) * NumAccesses;

      // Choose better solution for the current VF,
      // write down this decision and use it during vectorization.
      InstructionCost Cost;
      InstWidening Decision;
      if (InterleaveCost <= GatherScatterCost &&
          InterleaveCost < ScalarizationCost) {
        Decision = CM_Interleave;
        Cost = InterleaveCost;
      } else if (GatherScatterCost < ScalarizationCost) {
        Decision = CM_GatherScatter;
        Cost = GatherScatterCost;
      } else {
        Decision = CM_Scalarize;
        Cost = ScalarizationCost;
      }
      LLVM_DEBUG(
          dbgs() << "LV: Memory widening: InterleaveCost = " << InterleaveCost
                 << ", GatherScatterCost = " << GatherScatterCost
                 << ", ScalarizationCost = " << ScalarizationCost << '\n');

      // If the instructions belongs to an interleave group, the whole group
      // receives the same decision. The whole group receives the cost, but
      // the cost will actually be assigned to one instruction.
      if (const auto *Group = getInterleavedAccessGroup(&I)) {
        if (Decision == CM_Scalarize) {
          for (Instruction *I : Group->members())
            setWideningDecision(I, VF, Decision,
                                getMemInstScalarizationCost(I, VF));
        } else {
          setWideningDecision(Group, VF, Decision, Cost);
        }
      } else
        setWideningDecision(&I, VF, Decision, Cost);
    }
  }

  // Make sure that any load of address and any other address computation
  // remains scalar unless there is gather/scatter support. This avoids
  // inevitable extracts into address registers, and also has the benefit of
  // activating LSR more, since that pass can't optimize vectorized
  // addresses.
  if (TTI.prefersVectorizedAddressing())
    return;

  // Start with all scalar pointer uses.
  SmallSetVector<Instruction *, 8> AddrDefs;
  for (BasicBlock *BB : TheLoop->blocks())
    for (Instruction &I : *BB) {
      Instruction *PtrDef =
        dyn_cast_or_null<Instruction>(getLoadStorePointerOperand(&I));
      if (PtrDef && TheLoop->contains(PtrDef) &&
          getWideningDecision(&I, VF) != CM_GatherScatter)
        AddrDefs.insert(PtrDef);
    }

  // Add all instructions used to generate the addresses.
  SmallVector<Instruction *, 4> Worklist;
  append_range(Worklist, AddrDefs);
  while (!Worklist.empty()) {
    Instruction *I = Worklist.pop_back_val();
    for (auto &Op : I->operands())
      if (auto *InstOp = dyn_cast<Instruction>(Op))
        if (TheLoop->contains(InstOp) && !isa<PHINode>(InstOp) &&
            AddrDefs.insert(InstOp))
          Worklist.push_back(InstOp);
  }

  auto UpdateMemOpUserCost = [this, VF](LoadInst *LI) {
    // If there are direct memory op users of the newly scalarized load,
    // their cost may have changed because there's no scalarization
    // overhead for the operand. Update it.
    for (Instruction *U : LI->users()) {
      if (!isa<LoadInst, StoreInst>(U))
        continue;
      if (getWideningDecision(U, VF) != CM_Scalarize)
        continue;
      LLVM_DEBUG(
          dbgs() << "LV: Memory widening: updating decision for load user "
                 << *U << '\n');
      setWideningDecision(U, VF, CM_Scalarize,
                          getMemInstScalarizationCost(U, VF));
    }
  };
  for (auto *I : AddrDefs) {
    if (isa<LoadInst>(I)) {
      // Setting the desired widening decision should ideally be handled in
      // by cost functions, but since this involves the task of finding out
      // if the loaded register is involved in an address computation, it is
      // instead changed here when we know this is the case.
      InstWidening Decision = getWideningDecision(I, VF);
      if (!isPredicatedInst(I) &&
          (Decision == CM_Widen || Decision == CM_Widen_Reverse ||
           (!isUniformMemOp(*I, VF) && Decision == CM_Scalarize))) {
        // Scalarize a widened load of address or update the cost of a scalar
        // load of an address.
        LLVM_DEBUG(dbgs() << "LV: Memory widening: updating decision for load "
                          << *I << '\n');
        setWideningDecision(
            I, VF, CM_Scalarize,
            (VF.getKnownMinValue() *
             getMemoryInstructionCost(I, ElementCount::getFixed(1))));
        UpdateMemOpUserCost(cast<LoadInst>(I));
      } else if (const auto *Group = getInterleavedAccessGroup(I)) {
        // Scalarize all members of this interleaved group when any member
        // is used as an address. The address-used load skips scalarization
        // overhead, other members include it.
        for (Instruction *Member : Group->members()) {
          InstructionCost Cost = AddrDefs.contains(Member)
                                     ? (VF.getKnownMinValue() *
                                        getMemoryInstructionCost(
                                            Member, ElementCount::getFixed(1)))
                                     : getMemInstScalarizationCost(Member, VF);
          LLVM_DEBUG(
              dbgs()
              << "LV: Memory widening: updating decision for interleave member "
              << *Member << '\n');
          setWideningDecision(Member, VF, CM_Scalarize, Cost);
          UpdateMemOpUserCost(cast<LoadInst>(Member));
        }
      }
    } else {
      // Cannot scalarize fixed-order recurrence phis at the moment.
      if (isa<PHINode>(I) && Legal->isFixedOrderRecurrence(cast<PHINode>(I)))
        continue;

      // Make sure I gets scalarized and a cost estimate without
      // scalarization overhead.
      ForcedScalars[VF].insert(I);
    }
  }
}

bool LoopVectorizationCostModel::shouldConsiderInvariant(Value *Op) {
  if (!Legal->isInvariant(Op))
    return false;
  // Consider Op invariant, if it or its operands aren't predicated
  // instruction in the loop. In that case, it is not trivially hoistable.
  auto *OpI = dyn_cast<Instruction>(Op);
  return !OpI || !TheLoop->contains(OpI) ||
         (!isPredicatedInst(OpI) &&
          (!isa<PHINode>(OpI) || OpI->getParent() != TheLoop->getHeader()) &&
          all_of(OpI->operands(),
                 [this](Value *Op) { return shouldConsiderInvariant(Op); }));
}

InstructionCost
LoopVectorizationCostModel::getInstructionCost(Instruction *I,
                                               ElementCount VF) {
  // If we know that this instruction will remain uniform, check the cost of
  // the scalar version.
  if (isUniformAfterVectorization(I, VF))
    VF = ElementCount::getFixed(1);

  if (VF.isVector() && isProfitableToScalarize(I, VF))
    return InstsToScalarize[VF][I];

  // Forced scalars do not have any scalarization overhead.
  auto ForcedScalar = ForcedScalars.find(VF);
  if (VF.isVector() && ForcedScalar != ForcedScalars.end()) {
    auto InstSet = ForcedScalar->second;
    if (InstSet.count(I))
      return getInstructionCost(I, ElementCount::getFixed(1)) *
             VF.getKnownMinValue();
  }

  const auto &MinBWs = Config.getMinimalBitwidths();
  uint64_t InstrMinBWs = MinBWs.lookup(I);
  Type *RetTy = I->getType();
  if (canTruncateToMinimalBitwidth(I, VF))
    RetTy = IntegerType::get(RetTy->getContext(), InstrMinBWs);
  auto *SE = PSE.getSE();

  Type *VectorTy;
  if (isScalarAfterVectorization(I, VF)) {
    [[maybe_unused]] auto HasSingleCopyAfterVectorization =
        [this](Instruction *I, ElementCount VF) -> bool {
      if (VF.isScalar())
        return true;

      auto Scalarized = InstsToScalarize.find(VF);
      assert(Scalarized != InstsToScalarize.end() &&
             "VF not yet analyzed for scalarization profitability");
      return !Scalarized->second.count(I) &&
             llvm::all_of(I->users(), [&](User *U) {
               auto *UI = cast<Instruction>(U);
               return !Scalarized->second.count(UI);
             });
    };

    // With the exception of GEPs and PHIs, after scalarization there should
    // only be one copy of the instruction generated in the loop. This is
    // because the VF is either 1, or any instructions that need scalarizing
    // have already been dealt with by the time we get here. As a result,
    // it means we don't have to multiply the instruction cost by VF.
    assert(I->getOpcode() == Instruction::GetElementPtr ||
           I->getOpcode() == Instruction::PHI ||
           (I->getOpcode() == Instruction::BitCast &&
            I->getType()->isPointerTy()) ||
           HasSingleCopyAfterVectorization(I, VF));
    VectorTy = RetTy;
  } else
    VectorTy = toVectorizedTy(RetTy, VF);

  if (VF.isVector() && VectorTy->isVectorTy() &&
      !TTI.getNumberOfParts(VectorTy))
    return InstructionCost::getInvalid();

  // TODO: We need to estimate the cost of intrinsic calls.
  switch (I->getOpcode()) {
  case Instruction::GetElementPtr:
    // We mark this instruction as zero-cost because the cost of GEPs in
    // vectorized code depends on whether the corresponding memory instruction
    // is scalarized or not. Therefore, we handle GEPs with the memory
    // instruction cost.
    return 0;
  case Instruction::UncondBr:
  case Instruction::CondBr: {
    // In cases of scalarized and predicated instructions, there will be VF
    // predicated blocks in the vectorized loop. Each branch around these
    // blocks requires also an extract of its vector compare i1 element.
    // Note that the conditional branch from the loop latch will be replaced by
    // a single branch controlling the loop, so there is no extra overhead from
    // scalarization.
    bool ScalarPredicatedBB = false;
    CondBrInst *BI = dyn_cast<CondBrInst>(I);
    if (VF.isVector() && BI &&
        (PredicatedBBsAfterVectorization[VF].count(BI->getSuccessor(0)) ||
         PredicatedBBsAfterVectorization[VF].count(BI->getSuccessor(1))) &&
        BI->getParent() != TheLoop->getLoopLatch())
      ScalarPredicatedBB = true;

    if (ScalarPredicatedBB) {
      // Not possible to scalarize scalable vector with predicated instructions.
      if (VF.isScalable())
        return InstructionCost::getInvalid();
      // Return cost for branches around scalarized and predicated blocks.
      auto *VecI1Ty =
          VectorType::get(IntegerType::getInt1Ty(RetTy->getContext()), VF);
      return (TTI.getScalarizationOverhead(
                  VecI1Ty, APInt::getAllOnes(VF.getFixedValue()),
                  /*Insert*/ false, /*Extract*/ true, Config.CostKind) +
              (TTI.getCFInstrCost(Instruction::CondBr, Config.CostKind) *
               VF.getFixedValue()));
    }

    if (I->getParent() == TheLoop->getLoopLatch() || VF.isScalar())
      // The back-edge branch will remain, as will all scalar branches.
      return TTI.getCFInstrCost(Instruction::UncondBr, Config.CostKind);

    // This branch will be eliminated by if-conversion.
    return 0;
    // Note: We currently assume zero cost for an unconditional branch inside
    // a predicated block since it will become a fall-through, although we
    // may decide in the future to call TTI for all branches.
  }
  case Instruction::Switch: {
    if (VF.isScalar())
      return TTI.getCFInstrCost(Instruction::Switch, Config.CostKind);
    auto *Switch = cast<SwitchInst>(I);
    return Switch->getNumCases() *
           TTI.getCmpSelInstrCost(
               Instruction::ICmp,
               toVectorTy(Switch->getCondition()->getType(), VF),
               toVectorTy(Type::getInt1Ty(I->getContext()), VF),
               CmpInst::ICMP_EQ, Config.CostKind);
  }
  case Instruction::PHI: {
    auto *Phi = cast<PHINode>(I);

    // First-order recurrences are replaced by vector shuffles inside the loop.
    if (VF.isVector() && Legal->isFixedOrderRecurrence(Phi)) {
      return TTI.getShuffleCost(
          TargetTransformInfo::SK_Splice, cast<VectorType>(VectorTy),
          cast<VectorType>(VectorTy), Config.CostKind, {}, -1);
    }

    // Phi nodes in non-header blocks (not inductions, reductions, etc.) are
    // converted into select instructions. We require N - 1 selects per phi
    // node, where N is the number of incoming values.
    if (VF.isVector() && Phi->getParent() != TheLoop->getHeader()) {
      Type *ResultTy = Phi->getType();

      // All instructions in an Any-of reduction chain are narrowed to bool.
      // Check if that is the case for this phi node.
      auto *HeaderUser = find_singleton<PHINode>(
          Phi->users(), [this](User *U, bool) -> PHINode * {
            auto *Phi = dyn_cast<PHINode>(U);
            if (Phi && Phi->getParent() == TheLoop->getHeader())
              return Phi;
            return nullptr;
          });
      if (HeaderUser) {
        auto &ReductionVars = Legal->getReductionVars();
        auto Iter = ReductionVars.find(HeaderUser);
        if (Iter != ReductionVars.end() &&
            RecurrenceDescriptor::isAnyOfRecurrenceKind(
                Iter->second.getRecurrenceKind()))
          ResultTy = Type::getInt1Ty(Phi->getContext());
      }
      return (Phi->getNumIncomingValues() - 1) *
             TTI.getCmpSelInstrCost(
                 Instruction::Select, toVectorTy(ResultTy, VF),
                 toVectorTy(Type::getInt1Ty(Phi->getContext()), VF),
                 CmpInst::BAD_ICMP_PREDICATE, Config.CostKind);
    }

    // When tail folding with EVL, if the phi is part of an out of loop
    // reduction then it will be transformed into a wide vp_merge.
    if (VF.isVector() && foldTailWithEVL() &&
        Legal->getReductionVars().contains(Phi) &&
        !Config.isInLoopReduction(Phi)) {
      IntrinsicCostAttributes ICA(
          Intrinsic::vp_merge, toVectorTy(Phi->getType(), VF),
          {toVectorTy(Type::getInt1Ty(Phi->getContext()), VF)});
      return TTI.getIntrinsicInstrCost(ICA, Config.CostKind);
    }

    return TTI.getCFInstrCost(Instruction::PHI, Config.CostKind);
  }
  case Instruction::UDiv:
  case Instruction::SDiv:
  case Instruction::URem:
  case Instruction::SRem:
    if (VF.isVector() && isPredicatedInst(I)) {
      const auto [ScalarCost, MaskedCost] = getDivRemSpeculationCost(I, VF);
      return isDivRemScalarWithPredication(ScalarCost, MaskedCost) ? ScalarCost
                                                                   : MaskedCost;
    }
    // We've proven all lanes safe to speculate, fall through.
    [[fallthrough]];
  case Instruction::Add:
  case Instruction::Sub: {
    const HistogramInfo *HGram = Legal->getHistogramInfo(I);
    if (HGram && VF.isVector()) {
      // Assume that a non-constant update value (or a constant != 1) requires
      // a multiply, and add that into the cost.
      InstructionCost MulCost = TTI::TCC_Free;
      ConstantInt *RHS = dyn_cast<ConstantInt>(I->getOperand(1));
      if (!RHS || RHS->getZExtValue() != 1)
        MulCost = TTI.getArithmeticInstrCost(Instruction::Mul, VectorTy,
                                             Config.CostKind);

      // Find the cost of the histogram operation itself.
      Type *PtrTy = VectorType::get(HGram->Load->getPointerOperandType(), VF);
      Type *ScalarTy = I->getType();
      Type *MaskTy = VectorType::get(Type::getInt1Ty(I->getContext()), VF);
      IntrinsicCostAttributes ICA(Intrinsic::experimental_vector_histogram_add,
                                  Type::getVoidTy(I->getContext()),
                                  {PtrTy, ScalarTy, MaskTy});

      // Add the costs together with the add/sub operation.
      return TTI.getIntrinsicInstrCost(ICA, Config.CostKind) + MulCost +
             TTI.getArithmeticInstrCost(I->getOpcode(), VectorTy,
                                        Config.CostKind);
    }
    [[fallthrough]];
  }
  case Instruction::FAdd:
  case Instruction::FSub:
  case Instruction::Mul:
  case Instruction::FMul:
  case Instruction::FDiv:
  case Instruction::FRem:
  case Instruction::Shl:
  case Instruction::LShr:
  case Instruction::AShr:
  case Instruction::And:
  case Instruction::Or:
  case Instruction::Xor: {
    // If we're speculating on the stride being 1, the multiplication may
    // fold away.  We can generalize this for all operations using the notion
    // of neutral elements.  (TODO)
    if (I->getOpcode() == Instruction::Mul &&
        ((TheLoop->isLoopInvariant(I->getOperand(0)) &&
          PSE.getSCEV(I->getOperand(0))->isOne()) ||
         (TheLoop->isLoopInvariant(I->getOperand(1)) &&
          PSE.getSCEV(I->getOperand(1))->isOne())))
      return 0;

    // Certain instructions can be cheaper to vectorize if they have a constant
    // second vector operand. One example of this are shifts on x86.
    Value *Op2 = I->getOperand(1);
    if (!isa<Constant>(Op2) && TheLoop->isLoopInvariant(Op2) &&
        PSE.getSE()->isSCEVable(Op2->getType()) &&
        isa<SCEVConstant>(PSE.getSCEV(Op2))) {
      Op2 = cast<SCEVConstant>(PSE.getSCEV(Op2))->getValue();
    }
    auto Op2Info = TTI.getOperandInfo(Op2);
    if (Op2Info.Kind == TargetTransformInfo::OK_AnyValue &&
        shouldConsiderInvariant(Op2))
      Op2Info.Kind = TargetTransformInfo::OK_UniformValue;

    SmallVector<const Value *, 4> Operands(I->operand_values());
    return TTI.getArithmeticInstrCost(
        I->getOpcode(), VectorTy, Config.CostKind,
        {TargetTransformInfo::OK_AnyValue, TargetTransformInfo::OP_None},
        Op2Info, Operands, I, TLI);
  }
  case Instruction::FNeg: {
    return TTI.getArithmeticInstrCost(
        I->getOpcode(), VectorTy, Config.CostKind,
        {TargetTransformInfo::OK_AnyValue, TargetTransformInfo::OP_None},
        {TargetTransformInfo::OK_AnyValue, TargetTransformInfo::OP_None},
        I->getOperand(0), I);
  }
  case Instruction::Select: {
    SelectInst *SI = cast<SelectInst>(I);
    const SCEV *CondSCEV = SE->getSCEV(SI->getCondition());
    bool ScalarCond = (SE->isLoopInvariant(CondSCEV, TheLoop));

    const Value *Op0, *Op1;
    using namespace llvm::PatternMatch;
    if (!ScalarCond && (match(I, m_LogicalAnd(m_Value(Op0), m_Value(Op1))) ||
                        match(I, m_LogicalOr(m_Value(Op0), m_Value(Op1))))) {
      // select x, y, false --> x & y
      // select x, true, y --> x | y
      const auto [Op1VK, Op1VP] = TTI::getOperandInfo(Op0);
      const auto [Op2VK, Op2VP] = TTI::getOperandInfo(Op1);
      assert(Op0->getType()->getScalarSizeInBits() == 1 &&
              Op1->getType()->getScalarSizeInBits() == 1);

      return TTI.getArithmeticInstrCost(
          match(I, m_LogicalOr()) ? Instruction::Or : Instruction::And,
          VectorTy, Config.CostKind, {Op1VK, Op1VP}, {Op2VK, Op2VP}, {Op0, Op1},
          I);
    }

    Type *CondTy = SI->getCondition()->getType();
    if (!ScalarCond)
      CondTy = VectorType::get(CondTy, VF);

    CmpInst::Predicate Pred = CmpInst::BAD_ICMP_PREDICATE;
    if (auto *Cmp = dyn_cast<CmpInst>(SI->getCondition()))
      Pred = Cmp->getPredicate();
    return TTI.getCmpSelInstrCost(
        I->getOpcode(), VectorTy, CondTy, Pred, Config.CostKind,
        {TTI::OK_AnyValue, TTI::OP_None}, {TTI::OK_AnyValue, TTI::OP_None}, I);
  }
  case Instruction::ICmp:
  case Instruction::FCmp: {
    Type *ValTy = I->getOperand(0)->getType();

    if (canTruncateToMinimalBitwidth(I, VF)) {
      [[maybe_unused]] Instruction *Op0AsInstruction =
          dyn_cast<Instruction>(I->getOperand(0));
      assert((!canTruncateToMinimalBitwidth(Op0AsInstruction, VF) ||
              InstrMinBWs == MinBWs.lookup(Op0AsInstruction)) &&
             "if both the operand and the compare are marked for "
             "truncation, they must have the same bitwidth");
      ValTy = IntegerType::get(ValTy->getContext(), InstrMinBWs);
    }

    VectorTy = toVectorTy(ValTy, VF);
    return TTI.getCmpSelInstrCost(
        I->getOpcode(), VectorTy, CmpInst::makeCmpResultType(VectorTy),
        cast<CmpInst>(I)->getPredicate(), Config.CostKind,
        {TTI::OK_AnyValue, TTI::OP_None}, {TTI::OK_AnyValue, TTI::OP_None}, I);
  }
  case Instruction::Store:
  case Instruction::Load: {
    ElementCount Width = VF;
    if (Width.isVector()) {
      InstWidening Decision = getWideningDecision(I, Width);
      assert(Decision != CM_Unknown &&
             "CM decision should be taken at this point");
      if (getWideningCost(I, VF) == InstructionCost::getInvalid())
        return InstructionCost::getInvalid();
      if (Decision == CM_Scalarize)
        Width = ElementCount::getFixed(1);
    }
    VectorTy = toVectorTy(getLoadStoreType(I), Width);
    return getMemoryInstructionCost(I, VF);
  }
  case Instruction::BitCast:
    if (I->getType()->isPointerTy())
      return 0;
    [[fallthrough]];
  case Instruction::ZExt:
  case Instruction::SExt:
  case Instruction::FPToUI:
  case Instruction::FPToSI:
  case Instruction::FPExt:
  case Instruction::PtrToInt:
  case Instruction::IntToPtr:
  case Instruction::SIToFP:
  case Instruction::UIToFP:
  case Instruction::Trunc:
  case Instruction::FPTrunc: {
    // Computes the CastContextHint from a Load/Store instruction.
    auto ComputeCCH = [&](Instruction *I) -> TTI::CastContextHint {
      assert((isa<LoadInst>(I) || isa<StoreInst>(I)) &&
             "Expected a load or a store!");

      if (VF.isScalar() || !TheLoop->contains(I))
        return TTI::CastContextHint::Normal;

      switch (getWideningDecision(I, VF)) {
      case LoopVectorizationCostModel::CM_GatherScatter:
        return TTI::CastContextHint::GatherScatter;
      case LoopVectorizationCostModel::CM_Interleave:
        return TTI::CastContextHint::Interleave;
      case LoopVectorizationCostModel::CM_Scalarize:
      case LoopVectorizationCostModel::CM_Widen:
        // TODO: Add 'Compressed' hint (not needed for any targets yet).
        if (Legal->isCompressedLoadOrStore(I))
          return TTI::CastContextHint::None;
        return isPredicatedInst(I) ? TTI::CastContextHint::Masked
                                   : TTI::CastContextHint::Normal;
      case LoopVectorizationCostModel::CM_Widen_Reverse:
        return TTI::CastContextHint::Reversed;
      case LoopVectorizationCostModel::CM_Unknown:
        llvm_unreachable("Instr did not go through cost modelling?");
      case LoopVectorizationCostModel::CM_InvalidatedDecision:
        return TTI::CastContextHint::None;
      }

      llvm_unreachable("Unhandled case!");
    };

    unsigned Opcode = I->getOpcode();
    TTI::CastContextHint CCH = TTI::CastContextHint::None;
    // For Trunc, the context is the only user, which must be a StoreInst.
    if (Opcode == Instruction::Trunc || Opcode == Instruction::FPTrunc) {
      if (I->hasOneUse())
        if (StoreInst *Store = dyn_cast<StoreInst>(*I->user_begin()))
          CCH = ComputeCCH(Store);
    }
    // For Z/Sext, the context is the operand, which must be a LoadInst.
    else if (Opcode == Instruction::ZExt || Opcode == Instruction::SExt ||
             Opcode == Instruction::FPExt) {
      if (LoadInst *Load = dyn_cast<LoadInst>(I->getOperand(0)))
        CCH = ComputeCCH(Load);
    }

    // We optimize the truncation of induction variables having constant
    // integer steps. The cost of these truncations is the same as the scalar
    // operation.
    if (isOptimizableIVTruncate(I, VF)) {
      auto *Trunc = cast<TruncInst>(I);
      return TTI.getCastInstrCost(Instruction::Trunc, Trunc->getDestTy(),
                                  Trunc->getSrcTy(), CCH, Config.CostKind,
                                  Trunc);
    }

    Type *SrcScalarTy = I->getOperand(0)->getType();
    Instruction *Op0AsInstruction = dyn_cast<Instruction>(I->getOperand(0));
    if (canTruncateToMinimalBitwidth(Op0AsInstruction, VF))
      SrcScalarTy = IntegerType::get(SrcScalarTy->getContext(),
                                     MinBWs.lookup(Op0AsInstruction));
    Type *SrcVecTy =
        VectorTy->isVectorTy() ? toVectorTy(SrcScalarTy, VF) : SrcScalarTy;

    if (canTruncateToMinimalBitwidth(I, VF)) {
      // If the result type is <= the source type, there will be no extend
      // after truncating the users to the minimal required bitwidth.
      if (VectorTy->getScalarSizeInBits() <= SrcVecTy->getScalarSizeInBits() &&
          (I->getOpcode() == Instruction::ZExt ||
           I->getOpcode() == Instruction::SExt))
        return 0;
    }

    return TTI.getCastInstrCost(Opcode, VectorTy, SrcVecTy, CCH,
                                Config.CostKind, I);
  }
  case Instruction::Call:
    return getVectorCallCost(cast<CallInst>(I), VF);
  case Instruction::ExtractValue:
    return TTI.getInstructionCost(I, Config.CostKind);
  case Instruction::Alloca:
    // We cannot easily widen alloca to a scalable alloca, as
    // the result would need to be a vector of pointers.
    if (VF.isScalable())
      return InstructionCost::getInvalid();
    return TTI.getArithmeticInstrCost(Instruction::Mul, RetTy, Config.CostKind);
  case Instruction::Freeze:
    return TTI::TCC_Free;
  default:
    // This opcode is unknown. Assume that it is the same as 'mul'.
    return TTI.getArithmeticInstrCost(Instruction::Mul, VectorTy,
                                      Config.CostKind);
  } // end of switch.
}

void LoopVectorizationCostModel::collectValuesToIgnore() {
  // Ignore ephemeral values.
  CodeMetrics::collectEphemeralValues(TheLoop, AC, ValuesToIgnore);

  SmallVector<Value *, 4> DeadInterleavePointerOps;
  SmallVector<Value *, 4> DeadOps;

  // If a scalar epilogue is required, users outside the loop won't use
  // live-outs from the vector loop but from the scalar epilogue. Ignore them if
  // that is the case.
  bool RequiresScalarEpilogue = requiresScalarEpilogue(true);
  auto IsLiveOutDead = [this, RequiresScalarEpilogue](User *U) {
    return RequiresScalarEpilogue &&
           !TheLoop->contains(cast<Instruction>(U)->getParent());
  };

  // Returns true if the address of interleaved access I is used by its group.
  // VPlan uses the address of member 0 for store groups. For load groups, it
  // may use the address of the insert position instead.
  auto IsGroupAddress = [this](Instruction *I) {
    auto *Group = getInterleavedAccessGroup(I);
    return isa<StoreInst>(I) ? Group->getMember(0) == I
                             : Group->getInsertPos() == I;
  };

  LoopBlocksDFS DFS(TheLoop);
  DFS.perform(LI);
  for (BasicBlock *BB : reverse(make_range(DFS.beginRPO(), DFS.endRPO())))
    for (Instruction &I : reverse(*BB)) {
      if (VecValuesToIgnore.contains(&I) || ValuesToIgnore.contains(&I))
        continue;

      // Add instructions that would be trivially dead and are only used by
      // values already ignored to DeadOps to seed worklist.
      if (wouldInstructionBeTriviallyDead(&I, TLI) &&
          all_of(I.users(), [this, IsLiveOutDead](User *U) {
            return VecValuesToIgnore.contains(U) ||
                   ValuesToIgnore.contains(U) || IsLiveOutDead(U);
          }))
        DeadOps.push_back(&I);

      // For interleave groups, we only create a pointer for the start of the
      // interleave group. Queue up addresses of group members not used by the
      // group for further processing.
      if (isAccessInterleaved(&I)) {
        if (IsGroupAddress(&I))
          continue;
        Value *PointerOp = getLoadStorePointerOperand(&I);
        DeadInterleavePointerOps.push_back(PointerOp);
      }

      // Queue branches for analysis. They are dead, if their successors only
      // contain dead instructions.
      if (isa<CondBrInst>(&I))
        DeadOps.push_back(&I);
    }

  // Mark ops feeding interleave group members as free, if they are only used
  // by other dead computations.
  for (unsigned I = 0; I != DeadInterleavePointerOps.size(); ++I) {
    auto *Op = dyn_cast<Instruction>(DeadInterleavePointerOps[I]);
    if (!Op || !TheLoop->contains(Op) ||
        any_of(Op->users(), [this, &IsGroupAddress](User *U) {
          Instruction *UI = cast<Instruction>(U);
          return !VecValuesToIgnore.contains(U) &&
                 (!isAccessInterleaved(UI) || IsGroupAddress(UI));
        }))
      continue;
    VecValuesToIgnore.insert(Op);
    append_range(DeadInterleavePointerOps, Op->operands());
  }

  // Mark ops that would be trivially dead and are only used by ignored
  // instructions as free.
  BasicBlock *Header = TheLoop->getHeader();

  // Returns true if the block contains only dead instructions. Such blocks will
  // be removed by VPlan-to-VPlan transforms and won't be considered by the
  // VPlan-based cost model, so skip them in the legacy cost-model as well.
  auto IsEmptyBlock = [this](BasicBlock *BB) {
    return all_of(*BB, [this](Instruction &I) {
      return ValuesToIgnore.contains(&I) || VecValuesToIgnore.contains(&I) ||
             isa<UncondBrInst>(&I);
    });
  };
  SmallPtrSet<Instruction *, 16> ProcessedDeadOps;
  for (unsigned I = 0; I != DeadOps.size(); ++I) {
    auto *Op = dyn_cast<Instruction>(DeadOps[I]);

    // Check if the branch should be considered dead.
    if (auto *Br = dyn_cast_or_null<CondBrInst>(Op)) {
      BasicBlock *ThenBB = Br->getSuccessor(0);
      BasicBlock *ElseBB = Br->getSuccessor(1);
      // Don't considers branches leaving the loop for simplification.
      if (!TheLoop->contains(ThenBB) || !TheLoop->contains(ElseBB))
        continue;
      bool ThenEmpty = IsEmptyBlock(ThenBB);
      bool ElseEmpty = IsEmptyBlock(ElseBB);
      if ((ThenEmpty && ElseEmpty) ||
          (ThenEmpty && ThenBB->getSingleSuccessor() == ElseBB &&
           ElseBB->phis().empty()) ||
          (ElseEmpty && ElseBB->getSingleSuccessor() == ThenBB &&
           ThenBB->phis().empty())) {
        VecValuesToIgnore.insert(Br);
        DeadOps.push_back(Br->getCondition());
      }
      continue;
    }

    // Skip any op that shouldn't be considered dead.
    if (!Op || !TheLoop->contains(Op) ||
        (isa<PHINode>(Op) && Op->getParent() == Header) ||
        !wouldInstructionBeTriviallyDead(Op, TLI) ||
        any_of(Op->users(), [this, IsLiveOutDead](User *U) {
          return !VecValuesToIgnore.contains(U) &&
                 !ValuesToIgnore.contains(U) && !IsLiveOutDead(U);
        }))
      continue;

    // If all of Op's users are in ValuesToIgnore, add it to ValuesToIgnore
    // which applies for both scalar and vector versions. Otherwise it is only
    // dead in vector versions, so only add it to VecValuesToIgnore.
    bool BecameScalarDead = false;
    if (all_of(Op->users(),
               [this](User *U) { return ValuesToIgnore.contains(U); }))
      BecameScalarDead = ValuesToIgnore.insert(Op).second;

    VecValuesToIgnore.insert(Op);
    // Shared operands may be queued more than once. Propagate deadness once,
    // and again if an instruction previously dead only in the vector loop
    // becomes dead in the scalar loop too.
    if (ProcessedDeadOps.insert(Op).second || BecameScalarDead)
      append_range(DeadOps, Op->operands());
  }

  // Ignore type-promoting instructions we identified during reduction
  // detection.
  for (const RecurrenceDescriptor &RedDes :
       Legal->getReductionVars().values()) {
    VecValuesToIgnore.insert_range(RedDes.getCastInsts());
  }
  // Ignore type-casting instructions we identified during induction
  // detection.
  for (const InductionDescriptor &IndDes : Legal->getInductionVars().values())
    VecValuesToIgnore.insert_range(IndDes.getCastInsts());
}

void LoopVectorizationPlanner::plan(ElementCount UserVF, unsigned UserIC) {
  CM->collectValuesToIgnore();
  Config.collectElementTypesForWidening(&CM->ValuesToIgnore);

  FixedScalableVFPair MaxFactors = CM->computeMaxVF(UserVF, UserIC);
  if (!MaxFactors) // Cases that should not to be vectorized nor interleaved.
    return;
  Config.setMaxVFs(MaxFactors);

  Config.collectInLoopReductions();
  // Cases that may be vectorized may be optimized by unit stride predicates.
  // TODO: Currently unit stride predicates are added unconditionally, even if
  // they are not used for the selected VF (e.g. when only interleaving).
  if (MaxFactors.FixedVF.isVector() || MaxFactors.ScalableVF.isVector())
    Legal->collectUnitStridePredicates();

  auto VPlan1 = tryToBuildVPlan1();
  if (!VPlan1)
    return;

  LLVM_DEBUG(dbgs() << "LV: VPlan created successfully. Loop can be "
                       "vectorized.\n");

  if (!OrigLoop->isInnermost()) {
    // For outer loops, computeMaxVF returns a single non-scalar VF; build a
    // plan for that VF only.
    ElementCount VF =
        MaxFactors.FixedVF ? MaxFactors.FixedVF : MaxFactors.ScalableVF;
    buildVPlans(*VPlan1, VF, VF);
    LLVM_DEBUG(printPlans(dbgs()));
    return;
  }

  // Compute the minimal bitwidths required for integer operations in the loop
  // for later use by the cost model.
  Config.computeMinimalBitwidths();

  // Invalidate interleave groups if all blocks of loop will be predicated.
  if (CM->blockNeedsPredicationForAnyReason(OrigLoop->getHeader()) &&
      !useMaskedInterleavedAccesses(Opts, TTI)) {
    LLVM_DEBUG(dbgs() << "LV: Invalidate all interleaved groups due to "
                         "predication which requires masked-interleaved "
                         "support.\n");
    if (CM->InterleaveInfo.invalidateGroups())
      // Invalidating interleave groups also requires invalidating all decisions
      // based on them, which includes widening decisions and uniform and scalar
      // values.
      CM->invalidateCostModelingDecisions();
  }

  if (CM->foldTailByMasking())
    Legal->prepareToFoldTailByMasking();

  ElementCount MaxUserVF =
      UserVF.isScalable() ? MaxFactors.ScalableVF : MaxFactors.FixedVF;
  if (UserVF) {
    if (!ElementCount::isKnownLE(UserVF, MaxUserVF)) {
      reportVectorizationInfo(
          "UserVF ignored because it may be larger than the maximal safe VF",
          "InvalidUserVF", ORE, OrigLoop);
    } else {
      assert(UserVF.isPowerOf2() && "VF needs to be a power of two");
      // Collect the instructions (and their associated costs) that will be more
      // profitable to scalarize.
      CM->collectNonVectorizedAndSetWideningDecisions(UserVF);
      buildVPlans(*VPlan1, UserVF, UserVF);

      // For scalar VF, skip VPlan cost check as VPlan cost is designed for
      // vector VFs only.
      if (!VPlans.empty() && (VPlans.front()->getSingleVF() == UserVF) &&
          (UserVF.isScalar() ||
           cost(*VPlans.front(), UserVF, /*RU=*/nullptr).isValid())) {
        // Plan for epilogue only if we succeeded in building the Vplan for the
        // main loop.
        // Try to build a tail-folded epilogue Vplan. Otherwise build a regular
        // plan for the epilogue:
        if (!planForEpilogueTF()) {
          ElementCount EpilogueUserVF = EpilogueVectorizationForceVF;
          if (EpilogueUserVF.isVector() &&
              ElementCount::isKnownLT(EpilogueUserVF, UserVF)) {
            CM->collectNonVectorizedAndSetWideningDecisions(EpilogueUserVF);
            buildVPlans(*VPlan1, EpilogueUserVF, EpilogueUserVF);
          }
        }
        LLVM_DEBUG(dbgs() << "LV: Using user VF " << UserVF << ".\n");
        LLVM_DEBUG(printPlans(dbgs()));
        return;
      }
      VPlans.clear();
      reportVectorizationInfo("UserVF ignored because of invalid costs.",
                              "InvalidCost", ORE, OrigLoop);
    }
  }

  // Collect the Vectorization Factor Candidates.
  SmallVector<ElementCount> VFCandidates;
  for (auto VF = ElementCount::getFixed(1);
       ElementCount::isKnownLE(VF, MaxFactors.FixedVF); VF *= 2)
    VFCandidates.push_back(VF);
  for (auto VF = ElementCount::getScalable(1);
       ElementCount::isKnownLE(VF, MaxFactors.ScalableVF); VF *= 2)
    VFCandidates.push_back(VF);

  for (const auto &VF : VFCandidates) {
    // Collect Uniform and Scalar instructions after vectorization with VF.
    CM->collectNonVectorizedAndSetWideningDecisions(VF);
  }

  if (CM->WiderByteCountTableLoad) {
    // Keep the usual plans available if the wider byte count fails to lower.
    constexpr ElementCount NarrowVF = WiderByteCountVF.divideCoefficientBy(2);
    if (CM->UseEfficientByteCount) {
      buildVPlans(*VPlan1, ElementCount::getFixed(1),
                  NarrowVF.divideCoefficientBy(2));
      buildVPlans(*VPlan1, NarrowVF, NarrowVF);
    } else {
      buildVPlans(*VPlan1, ElementCount::getFixed(1), NarrowVF);
    }
    buildVPlans(*VPlan1, WiderByteCountVF, WiderByteCountVF);
    if (MaxFactors.FixedVF == FullByteCountVF)
      buildVPlans(*VPlan1, FullByteCountVF, FullByteCountVF);
  } else {
    buildVPlans(*VPlan1, ElementCount::getFixed(1), MaxFactors.FixedVF);
  }
  buildVPlans(*VPlan1, ElementCount::getScalable(1), MaxFactors.ScalableVF);

  LLVM_DEBUG(printPlans(dbgs()));
}

bool LoopVectorizationPlanner::planForEpilogueTF() {
  EpilogueLowering EpilogueTailLoweringStatus = getEpilogueTailLowering(
      Opts, *CM, OrigLoop, ORE, *Legal, Config.getHints(), &TTI);
  if (EpilogueTailLoweringStatus !=
      EpilogueLowering::CM_EpilogueNotNeededFoldTail)
    return false;
  LLVM_DEBUG(dbgs() << "LV: epilogue tail-folding is enabled\n");

  auto EpilogueTfCM = std::make_unique<LoopVectorizationCostModel>(
      EpilogueTailLoweringStatus, OrigLoop, PSE, LI, Legal, TTI, TLI, CM->AC,
      ORE, CM->GetBFI, CM->TheFunction, CM->InterleaveInfo, Config);

  assert(!EpilogueTfCM->isEpilogueAllowed() &&
         "Epilogue tail-folding is expected to be enabled");

  LLVM_DEBUG(dbgs() << "LV: plan for tail-folded epilogue\n");

  EpilogueTfCM->ValuesToIgnore.insert_range(CM->ValuesToIgnore);
  EpilogueTfCM->VecValuesToIgnore.insert_range(CM->VecValuesToIgnore);

  // Save the default CM and install the epilogueTFCM in its place.
  std::unique_ptr<LoopVectorizationCostModel> SavedCM =
      std::exchange(CM, std::move(EpilogueTfCM));
  scope_exit RestoreCM([this, &SavedCM] {
    CM = std::move(SavedCM);
    assert(CM && "Cost model expected to be alive");
  });

  FixedScalableVFPair MaxFactors =
      CM->computeMaxVF(EpilogueVectorizationForceVF, /*UserIC*/ 1);
  if (!MaxFactors || !CM->foldTailByMasking()) {
    // Cases that should not be vectorized or tail-folded.
    reportVectorizationInfo("This case of epilogue loop can't be tail-folded",
                            "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    return false;
  }
  ElementCount MaxSafeVF = EpilogueVectorizationForceVF.isScalable()
                               ? MaxFactors.ScalableVF
                               : MaxFactors.FixedVF;
  // TODO: A forced fixed-width main VF disables scalable vectorization, so the
  // max safe scalable VF is 0 and fixed-main/scalable-epilogue combinations are
  // always rejected. Compute the epilogue's max safe VF independently of the
  // forced main VF, so that a fixed-width main loop with a scalable tail-folded
  // epilogue can still be forced.
  if (!ElementCount::isKnownLE(EpilogueVectorizationForceVF, MaxSafeVF)) {
    reportVectorizationInfo(
        "EpilogueVF ignored because it may be larger than the maximal safe VF",
        "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    return false;
  }

  if (CM->getTailFoldingStyle() != TailFoldingStyle::DataAndControlFlow) {
    reportVectorizationInfo("Right now tail-folded epilogue is supported only "
                            "for DataAndControlFlow tail-folding style.",
                            "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    return false;
  }

  auto VPlan1 = tryToBuildVPlan1();

  if (!VPlan1) {
    reportVectorizationInfo(
        "Failed to build initial tail-folded epilogue VPlan",
        "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    return false;
  }

  Legal->prepareToFoldTailByMasking();

  // Collect the instructions (and their associated costs) that will be more
  // profitable to scalarize.
  CM->collectNonVectorizedAndSetWideningDecisions(EpilogueVectorizationForceVF);

  size_t NumPlansBefore = VPlans.size();
  buildVPlans(*VPlan1, EpilogueVectorizationForceVF,
              EpilogueVectorizationForceVF);

  // Building the tail-folded VPlan may fail, e.g. maxnum/minnum reductions
  // without nnan need a scalar tail.
  // Check that a VPlan is successfully built:
  if (VPlans.size() == NumPlansBefore) {
    reportVectorizationInfo("Failed to build tail-folded epilogue VPlan",
                            "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    return false;
  }
  VPlan &Plan = *VPlans.back();
  assert(Plan.getSingleVF() == EpilogueVectorizationForceVF &&
         Plan.hasTailFolded() &&
         "Expected to build a valid tail-folded VPlan with epilogue VF");

  // Validate that VPlan has a mask to make sure that the epilogue loop
  // terminates correctly:
  if (none_of(Plan.getVectorLoopRegion()->getEntryBasicBlock()->phis(),
              IsaPred<VPActiveLaneMaskPHIRecipe>)) {
    reportVectorizationInfo(
        "Tail-folded epilogue has no active-lane-mask exit, so it may not "
        "terminate, can't apply tail-folded epilogue",
        "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    VPlans.pop_back();
    return false;
  }

  if (!cost(Plan, EpilogueVectorizationForceVF, /*RU=*/nullptr).isValid()) {
    VPlans.pop_back();
    reportVectorizationInfo("This case of epilogue loop can't be tail-folded "
                            "- Invalid costs",
                            "InvalidTailFoldedEpilogue", ORE, OrigLoop);
    return false;
  }
  LLVM_DEBUG(dbgs() << "LV: Tail-folded epilogue VPlan is created\n");
  return true;
}

VPCostContext::VPCostContext(const TargetLibraryInfo &TLI, const VPlan &Plan,
                             LoopVectorizationCostModel &CM,
                             VFSelectionContext &Config,
                             bool ReusePrintingSlotTracker)
    : Opts(Config.getOpts()), TTI(Config.getTTI()), TLI(TLI),
      LLVMCtx(Plan.getContext()), CM(CM), Config(Config),
      CostKind(Config.CostKind), PSE(Config.getPSE()), L(Config.getLoop()) {
#if !defined(NDEBUG) || defined(LLVM_ENABLE_DUMP)
  if (ReusePrintingSlotTracker)
    PlanForSlotTracker = &Plan;
#endif
}

InstructionCost VPCostContext::getLegacyCost(Instruction *UI,
                                             ElementCount VF) const {
  assert(!Opts.force_vplan_cost_model && "Unexpectedly calling getLegacyCost");
  InstructionCost Cost = CM.getInstructionCost(UI, VF);
  if (Cost.isValid() && Opts.force_target_instruction_cost)
    return InstructionCost(*Opts.force_target_instruction_cost);
  return Cost;
}

bool VPCostContext::skipCostComputation(Instruction *UI, bool IsVector) const {
  return CM.ValuesToIgnore.contains(UI) ||
         (IsVector && CM.VecValuesToIgnore.contains(UI)) ||
         SkipCostComputation.contains(UI);
}

void VPCostContext::invalidateWideningDecision(Instruction *I,
                                               ElementCount VF) {
  CM.setWideningDecision(I, VF,
                         LoopVectorizationCostModel::CM_InvalidatedDecision, 0);
}

bool VPCostContext::willBeScalarized(Instruction *I, ElementCount VF) const {
  return CM.isScalarWithPredication(I, VF) ||
         CM.isUniformAfterVectorization(I, VF) || CM.isForcedScalar(I, VF) ||
         (VF.isVector() && CM.isProfitableToScalarize(I, VF));
}

bool VPCostContext::isMaskRequired(Instruction *I) const {
  return CM.isMaskRequired(I);
}

bool VPCostContext::executesAtMostOnce(const VPlan &Plan, ElementCount VF) {
  auto *TC = dyn_cast_if_present<ConstantInt>(
      Plan.getTripCount()->getUnderlyingValue());
  return TC && TC->getValue().ule(VF.getKnownMinValue());
}

InstructionCost
LoopVectorizationPlanner::precomputeCosts(VPlan &Plan, ElementCount VF,
                                          VPCostContext &CostCtx) const {
  InstructionCost Cost;

  // If the vector loop gets executed exactly once with the given VF, ignore the
  // costs of comparison and induction instructions, as they'll get simplified
  // away.
  // TODO: Remove this code after stepping away from the legacy cost model and
  // adding code to simplify VPlans before calculating their costs.
  auto TC = getSmallConstantTripCount(PSE.getSE(), OrigLoop);
  if (TC == VF && !Plan.hasTailFolded())
    addFullyUnrolledInstructionsToIgnore(OrigLoop, Legal->getInductionVars(),
                                         CostCtx.SkipCostComputation);

  // Don't apply special costs when instruction cost is forced to make sure the
  // forced cost is used for each recipe.
  if (Opts.force_target_instruction_cost || Opts.force_vplan_cost_model)
    return Cost;

  // Only charge legacy scalarization costs for instructions VPlan replicates,
  // and for forced scalars only if VPlan replicates them per lane.
  SmallPtrSet<Instruction *, 8> Replicated, ReplicatedPerLane;
  for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
           vp_depth_first_deep(Plan.getVectorLoopRegion()->getEntry())))
    for (VPReplicateRecipe &RepR : make_isa_range<VPReplicateRecipe>(*VPBB)) {
      Replicated.insert(RepR.getUnderlyingInstr());
      if (!RepR.isSingleScalar())
        ReplicatedPerLane.insert(RepR.getUnderlyingInstr());
    }

  // Pre-compute costs for instructions that are forced-scalar or profitable to
  // scalarize. For most such instructions, their scalarization costs are
  // accounted for here using the legacy cost model. However, some opcodes
  // (see UseVPlanCostModel below) and instructions VPlan does not replicate
  // are excluded and instead modeled by the VPlan cost model.
  for (Instruction *ForcedScalar : CostCtx.CM.ForcedScalars[VF]) {
    if (!ReplicatedPerLane.contains(ForcedScalar) ||
        CostCtx.skipCostComputation(ForcedScalar, VF.isVector()))
      continue;
    CostCtx.SkipCostComputation.insert(ForcedScalar);
    InstructionCost ForcedCost = CostCtx.getLegacyCost(ForcedScalar, VF);
    LLVM_DEBUG({
      dbgs() << "Cost of " << ForcedCost << " for VF " << VF
             << ": forced scalar " << *ForcedScalar << "\n";
    });
    Cost += ForcedCost;
  }

  // Don't apply legacy scalarization costs if nothing remains scalar &
  // predicated.
  if (!hasReplicatorRegion(Plan))
    return Cost;

  auto UseVPlanCostModel = [](Instruction *I) -> bool {
    switch (I->getOpcode()) {
    case Instruction::SDiv:
    case Instruction::UDiv:
    case Instruction::SRem:
    case Instruction::URem:
      return true;
    default:
      return false;
    }
  };
  for (const auto &[Scalarized, ScalarCost] : CostCtx.CM.InstsToScalarize[VF]) {
    if (!Replicated.contains(Scalarized) || UseVPlanCostModel(Scalarized) ||
        CostCtx.skipCostComputation(Scalarized, VF.isVector()))
      continue;
    CostCtx.SkipCostComputation.insert(Scalarized);
    LLVM_DEBUG({
      dbgs() << "Cost of " << ScalarCost << " for VF " << VF
             << ": profitable to scalarize " << *Scalarized << "\n";
    });
    Cost += ScalarCost;
  }

  return Cost;
}

#ifndef NDEBUG
/// Returns the frequency with which \p VPBB executes, as recorded on its
/// recipes. All recipes of a block share the same frequency.
static std::optional<VPExecutionFrequency>
getRecordedExecutionFrequency(const VPBasicBlock *VPBB) {
  if (VPBB->empty())
    return std::nullopt;
  return cast<VPInstruction>(&VPBB->front())->getExecutionFrequency();
}
#endif

InstructionCost LoopVectorizationPlanner::cost(VPlan &Plan, ElementCount VF,
                                               VPRegisterUsage *RU) const {
  VPCostContext CostCtx(*TLI, Plan, *CM, Config,
                        /*ReusePrintingSlotTracker=*/true);
  InstructionCost Cost = precomputeCosts(Plan, VF, CostCtx);
  LLVM_DEBUG(dbgs() << "Precomputed costs for VF " << VF << ": " << Cost
                    << '\n');

  // Now compute and add the VPlan-based cost.
  Cost += Plan.cost(VF, CostCtx);

  // Add the cost of spills due to excess register usage
  if (RU && Config.shouldConsiderRegPressureForVF(VF)) {
    InstructionCost SpillCost = RU->spillCost(
        TTI, Config.CostKind, Opts.force_target_num_vector_regs.value_or(0));
    LLVM_DEBUG(dbgs() << "Spill costs for VF " << VF << ": " << SpillCost
                      << '\n');
    Cost += SpillCost;
  }

#ifndef NDEBUG
  unsigned EstimatedWidth = estimateElementCount(Plan.getEffectiveVF(VF),
                                                 Config.getVScaleForTuning());
  LLVM_DEBUG(dbgs() << "Cost for VF " << VF << ": " << Cost
                    << " (Estimated cost per lane: ");
  if (Cost.isValid()) {
    APFloat CostPerLane(APFloat::IEEEdouble());
    APFloat EstimatedWidthAsAPFloat(APFloat::IEEEdouble());
    (void)CostPerLane.convertFromAPInt(APInt(64, (uint64_t)Cost.getValue()),
                                       false, APFloat::rmTowardZero);
    (void)EstimatedWidthAsAPFloat.convertFromAPInt(
        APInt(64, (uint64_t)EstimatedWidth), false, APFloat::rmTowardZero);
    (void)CostPerLane.divide(EstimatedWidthAsAPFloat, APFloat::rmTowardZero);

    SmallString<16> Str;
    CostPerLane.toString(Str, 3);
    LLVM_DEBUG(dbgs() << Str);
  } else /* No point dividing an invalid cost - it will still be invalid */
    LLVM_DEBUG(dbgs() << "Invalid");
  LLVM_DEBUG(dbgs() << ")\n");
#endif
  return Cost;
}

std::pair<VectorizationFactor, VPlan *>
LoopVectorizationPlanner::computeBestVF() {
  if (VPlans.empty())
    return {VectorizationFactor::Disabled(), nullptr};
  // If there is a single VPlan with a single VF, return it directly.
  VPlan &FirstPlan = *VPlans[0];

  ElementCount UserVF = Config.getHints().getWidth();
  if (VPlans.size() == 1) {
    // For outer loops, the plan has a single vector VF determined by the
    // heuristic.
    assert((FirstPlan.hasScalarVFOnly() || hasPlanWithVF(UserVF) ||
            FirstPlan.isOuterLoop()) &&
           "must have a single scalar VF, UserVF or an outer loop");
    return {VectorizationFactor(FirstPlan.getSingleVF(), 0, 0), &FirstPlan};
  }

  if (hasPlanWithVF(UserVF) && hasForcedEpilogueVF() && VPlans.size() == 2) {
    assert(VPlans[0]->getSingleVF() == UserVF &&
           "expected second plan to be for the forced UserVF");
    assert(VPlans[1]->getSingleVF() == EpilogueVectorizationForceVF &&
           "expected first plan to be for the forced epilogue VF");
    return {VectorizationFactor(UserVF, 0, 0), VPlans[0].get()};
  }

  LLVM_DEBUG(dbgs() << "LV: Computing best VF using cost kind: "
                    << (Config.CostKind == TTI::TCK_RecipThroughput
                            ? "Reciprocal Throughput\n"
                        : Config.CostKind == TTI::TCK_Latency
                            ? "Instruction Latency\n"
                        : Config.CostKind == TTI::TCK_CodeSize ? "Code Size\n"
                        : Config.CostKind == TTI::TCK_SizeAndLatency
                            ? "Code Size and Latency\n"
                            : "Unknown\n"));

  ElementCount ScalarVF = ElementCount::getFixed(1);
  assert(FirstPlan.hasVF(ScalarVF) &&
         "More than a single plan/VF w/o any plan having scalar VF");

  // TODO: Compute scalar cost using VPlan-based cost model.
  InstructionCost ScalarCost = CM->expectedCost(ScalarVF);
  LLVM_DEBUG(dbgs() << "LV: Scalar loop costs: " << ScalarCost << ".\n");
  VectorizationFactor ScalarFactor(ScalarVF, ScalarCost, ScalarCost);
  VectorizationFactor BestFactor = ScalarFactor;

  bool ForceVectorization =
      Config.getHints().getForce() == LoopVectorizeHints::FK_Enabled;
  if (ForceVectorization) {
    // Ignore scalar width, because the user explicitly wants vectorization.
    // Initialize cost to max so that VF = 2 is, at least, chosen during cost
    // evaluation.
    BestFactor.Cost = InstructionCost::getMax();
  }

  VPlan *PlanForBestVF = &FirstPlan;
  ElementCount ExactTC = getSmallConstantTripCount(PSE.getSE(), OrigLoop);

  for (auto &P : VPlans) {
    ArrayRef<ElementCount> VFs(P->vectorFactors().begin(),
                               P->vectorFactors().end());

    // For loops where the Trip Count is below the TailFoldingThreshold, only
    // consider the largest VF to result in at most one vector iteration, and at
    // most one scalar iteration.
    // FIXME: Encode this decision directly in LVPlanner.
    if (!ForceVectorization && P->hasScalarTail() && ExactTC.isFixed() &&
        ExactTC.getFixedValue() > 0 &&
        ExactTC.getFixedValue() <= TTI.getMinTripCountTailFoldingThreshold()) {
      VFs = VFs.take_back(1);
    }

    SmallVector<VPRegisterUsage, 8> RUs;
    bool ConsiderRegPressure = any_of(VFs, [this](ElementCount VF) {
      return Config.shouldConsiderRegPressureForVF(VF);
    });
    if (ConsiderRegPressure)
      RUs = calculateRegisterUsageForPlan(*P, VFs, TTI);

    for (unsigned I = 0; I < VFs.size(); I++) {
      ElementCount VF = VFs[I];
      if (VF.isScalar())
        continue;
      if (!ForceVectorization && !willGenerateVectors(*P, VF, TTI)) {
        LLVM_DEBUG(
            dbgs()
            << "LV: Not considering vector loop of width " << VF
            << " because it will not generate any vector instructions.\n");
        continue;
      }
      if (Config.OptForSize && !ForceVectorization && hasReplicatorRegion(*P)) {
        LLVM_DEBUG(
            dbgs()
            << "LV: Not considering vector loop of width " << VF
            << " because it would cause replicated blocks to be generated,"
            << " which isn't allowed when optimizing for size.\n");
        continue;
      }

      InstructionCost Cost =
          cost(*P, VF, ConsiderRegPressure ? &RUs[I] : nullptr);
      VectorizationFactor CurrentFactor(VF, Cost, ScalarCost);

      if (isMoreProfitable(CurrentFactor, *P, BestFactor, *PlanForBestVF,
                           P->hasScalarTail())) {
        BestFactor = CurrentFactor;
        PlanForBestVF = P.get();
      }

      // If profitable add it to ProfitableVF list.
      if (isMoreProfitable(CurrentFactor, *P, ScalarFactor, FirstPlan,
                           P->hasScalarTail()))
        ProfitableVFs.push_back(CurrentFactor);
    }
  }

  VPlan &BestPlan = *PlanForBestVF;

  assert((BestFactor.Width.isScalar() || BestFactor.ScalarCost > 0) &&
         "when vectorizing, the scalar cost must be computed.");

  LLVM_DEBUG(dbgs() << "LV: Selecting VF: " << BestFactor.Width << ".\n");
  return {BestFactor, &BestPlan};
}

LoopVectorizationPlanner::LoopVectorizationPlanner(
    Loop *L, LoopInfo *LI, DominatorTree *DT, const TargetLibraryInfo *TLI,
    const TargetTransformInfo &TTI, LoopVectorizationLegality *Legal,
    std::unique_ptr<LoopVectorizationCostModel> CM, VFSelectionContext &Config,
    PredicatedScalarEvolution &PSE, OptimizationRemarkEmitter *ORE,
    std::function<const BranchProbabilityInfo &()> GetBPI)
    : Opts(Config.getOpts()), OrigLoop(L), LI(LI), DT(DT), TLI(TLI), TTI(TTI),
      Legal(Legal), CM(std::move(CM)), Config(Config), PSE(PSE), ORE(ORE),
      GetBPI(GetBPI) {}

LoopVectorizationPlanner::~LoopVectorizationPlanner() = default;

void LoopVectorizationPlanner::clearCostModel() { CM.reset(); }

namespace {
/// The scalar header computes the first-byte result even when the scan is
/// long enough to use SIMD. On success we enter the vector loop at its
/// original starting point, preserving the minimum vector trip count.
class FirstByteCheck {
  CondBrInst *Branch;
  BasicBlock *Exit;
  DenseMap<Value *, Value *> Starts;

  FirstByteCheck(CondBrInst *Branch, BasicBlock *Exit)
      : Branch(Branch), Exit(Exit) {}

public:
  static std::optional<FirstByteCheck>
  get(Loop &L, const LoopVectorizationLegality &Legal,
      const TargetTransformInfo &TTI);

  void insertOnVectorPath(Loop &L, BasicBlock &VectorPH, LoopInfo &LI,
                          DominatorTree &DT, ScalarEvolution &SE);
};
} // namespace

std::optional<FirstByteCheck>
FirstByteCheck::get(Loop &L, const LoopVectorizationLegality &Legal,
                    const TargetTransformInfo &TTI) {
  if (L.getNumBlocks() != 2 || Legal.hasUncountableExitWithSideEffects())
    return std::nullopt;

  BasicBlock *Header = L.getHeader();
  auto *Branch = dyn_cast<CondBrInst>(Header->getTerminator());
  if (!Branch)
    return std::nullopt;
  BasicBlock *Latch = L.getLoopLatch();
  BasicBlock *Continue = Branch->getSuccessor(0);
  BasicBlock *Exit = Branch->getSuccessor(1);
  if (Exit == Latch)
    std::swap(Continue, Exit);
  if (Continue != Latch || L.contains(Exit))
    return std::nullopt;

  // Avoid the extra check when the profile gives no weight to the early
  // exit. The vector loop still handles that exit.
  uint64_t TrueWeight, FalseWeight;
  if (!extractBranchWeights(*Branch, TrueWeight, FalseWeight) ||
      (Branch->getSuccessor(0) == Exit ? TrueWeight : FalseWeight) == 0)
    return std::nullopt;

  const Function &F = *Header->getParent();
  if (F.hasFnAttribute(Attribute::SanitizeMemory) ||
      F.hasFnAttribute(Attribute::SanitizeMemTag))
    return std::nullopt;

  FirstByteCheck Check(Branch, Exit);
  for (PHINode &Phi : Header->phis()) {
    if (!Legal.getInductionVars().contains(&Phi))
      return std::nullopt;
    Value *Start = Phi.getIncomingValueForBlock(L.getLoopPreheader());
    if (isa<UndefValue>(Start))
      return std::nullopt;
    Check.Starts.try_emplace(&Phi, Start);
  }

  // Limit the duplicate to a cheap scan header. In particular, exclude
  // operations that need not yield the same value on repeated evaluation,
  // such as freeze, and loads with observable effects.
  InstructionCost Cost = 0;
  unsigned NumLoads = 0;
  for (Instruction &I : *Header) {
    if (isa<PHINode, DbgInfoIntrinsic>(I))
      continue;
    if (auto *Load = dyn_cast<LoadInst>(&I)) {
      if (!Load->isSimple() || mustSuppressSpeculation(*Load) ||
          !Load->getType()->isIntegerTy(8) || ++NumLoads > 2)
        return std::nullopt;
    } else if (&I != Branch &&
               !isa<GetElementPtrInst, ICmpInst, ZExtInst, TruncInst>(I) &&
               !I.isBitwiseLogicOp() && I.getOpcode() != Instruction::Add &&
               I.getOpcode() != Instruction::Sub) {
      return std::nullopt;
    }
    if (llvm::any_of(I.operands(), [](Value *V) { return isa<UndefValue>(V); }))
      return std::nullopt;
    Cost += TTI.getInstructionCost(&I, TTI::TCK_CodeSize);
  }
  if (!Cost.isValid() || Cost > 8 * TTI::TCC_Basic)
    return std::nullopt;
  return Check;
}

void FirstByteCheck::insertOnVectorPath(Loop &L, BasicBlock &VectorPH,
                                        LoopInfo &LI, DominatorTree &DT,
                                        ScalarEvolution &SE) {
  BasicBlock *Pred = VectorPH.getSinglePredecessor();
  if (!Pred || !VectorPH.phis().empty())
    return;

  SE.forgetTopmostLoop(&L);
  SE.forgetBlockAndLoopDispositions();
  BasicBlock *CheckBB =
      SplitEdge(Pred, &VectorPH, &DT, &LI, nullptr, "vector.first.check");
  BasicBlock *Header = Branch->getParent();
  auto Remap = [&](Value *V) { return Starts.lookup_or(V, V); };
  for (Instruction &I : *Header) {
    if (isa<PHINode, DbgInfoIntrinsic>(I) || &I == Branch)
      continue;
    Instruction *Copy = I.clone();
    Copy->dropUnknownNonDebugMetadata();
    for (Use &U : Copy->operands())
      U.set(Remap(U.get()));
    Copy->insertBefore(CheckBB->getTerminator()->getIterator());
    Copy->setName(I.getName() + ".first");
    Starts.try_emplace(&I, Copy);
  }

  // Reproduce the scalar exit's live-outs from original induction starts
  // and cloned instructions. The loop-wide branch weights do not describe
  // the distribution of the first byte.
  for (PHINode &Phi : Exit->phis())
    Phi.addIncoming(Remap(Phi.getIncomingValueForBlock(Header)), CheckBB);
  BasicBlock *TrueBB = Branch->getSuccessor(0) == Exit ? Exit : &VectorPH;
  BasicBlock *FalseBB = TrueBB == Exit ? &VectorPH : Exit;
  auto *OldTerm = CheckBB->getTerminator();
  IRBuilder<> Builder(OldTerm);
  Builder.SetCurrentDebugLocation(Branch->getDebugLoc());
  Builder.CreateCondBr(Remap(Branch->getCondition()), TrueBB, FalseBB);
  OldTerm->eraseFromParent();
  DT.insertEdge(CheckBB, Exit);
}

namespace {
/// Recognize directives before the vectorizer adds its own runtime-unroll hint.
static bool hasRemainderUnrollDirective(const Loop &L,
                                       bool AllowRuntimeDisable = false) {
  if (hasDisableAllTransformsHint(&L))
    return true;
  MDNode *LoopID = L.getLoopID();
  return LoopID && any_of(drop_begin(LoopID->operands()), [&](const MDOperand &Op) {
    auto *Node = dyn_cast_or_null<MDNode>(Op.get());
    if (!Node || !Node->getNumOperands())
      return false;
    auto *Name = dyn_cast_or_null<MDString>(Node->getOperand(0));
    if (!Name)
      return false;
    StringRef Key = Name->getString();
    if (AllowRuntimeDisable && Key == "llvm.loop.unroll.runtime.disable")
      return false;
    return Key.starts_with("llvm.loop.unroll.") ||
           Key.starts_with("llvm.loop.unroll_and_jam.");
  });
}

static Value *getByteCountMask(IRBuilder<> &B, Value *Bytes,
                               Constant *Biases) {
  Type *WideBytes = Bytes->getType();
  // The unsigned index shift bounds every lane to 0–15.
  Value *Hi = B.CreateLShr(Bytes, 4, "class.hi");
  Value *Bias = B.CreateIntrinsic(Intrinsic::vector_shuffle,
                                  {WideBytes, WideBytes}, {Biases, Hi});
  Value *Shifted = B.CreateAdd(Bytes, Bias);
  return B.CreateBitCast(B.CreateIsNeg(Shifted), B.getInt16Ty());
}

/// Replace the unconditional byte count with a sign test on shuffled biases.
/// Perform the fusion after plan emission to preserve the plan's VF, memory
/// accesses, and reduction recurrence.
static void lowerByteCountWithShuffle(BasicBlock &Header, unsigned NumBytes,
                                      const TargetTransformInfo &TTI,
                                      TTI::TargetCostKind CostKind,
                                      ScalarEvolution &SE) {
  using namespace PatternMatch;
  auto *I8 = Type::getInt8Ty(Header.getContext());
  auto *I64 = Type::getInt64Ty(Header.getContext());
  auto *Bytes = FixedVectorType::get(I8, NumBytes);
  auto *WideBytes = FixedVectorType::get(I8, 16);
  if (!TTI.isTypeLegal(WideBytes) ||
      !hasCheapByteCountPopcount(TTI, I64, CostKind))
    return;

  IntrinsicInst *Reduce = nullptr;
  for (Instruction &I : Header)
    if (auto *II = dyn_cast<IntrinsicInst>(&I);
        II && II->getIntrinsicID() == Intrinsic::vector_reduce_add &&
        II->getArgOperand(0)->getType() ==
            FixedVectorType::get(I64, NumBytes)) {
      if (Reduce)
        return;
      Reduce = II;
    }
  Value *Predicate;
  if (!Reduce || !Reduce->hasOneUse() ||
      !match(Reduce->getArgOperand(0), m_OneUse(m_ZExt(m_Value(Predicate)))) ||
      Predicate->getType() !=
          FixedVectorType::get(Type::getInt1Ty(Header.getContext()), NumBytes))
    return;
  auto *Update = cast<Instruction>(*Reduce->user_begin());
  PHINode *Total;
  if (!match(Update, m_c_Add(m_Specific(Reduce), m_Phi(Total))) ||
      Total->getParent() != &Header)
    return;
  int Backedge = Total->getBasicBlockIndex(&Header);
  if (Backedge < 0 || Total->getIncomingValue(Backedge) != Update)
    return;

  SmallPtrSet<Instruction *, 8> Classifier;
  Instruction *Frozen = nullptr;
  // Accept only a small, lane-wise expression on a single frozen byte load.
  auto Match = [&](auto &Self, Value *V) -> bool {
    if (auto *C = dyn_cast<Constant>(V))
      return isa_and_nonnull<ConstantInt>(C->getSplatValue());
    auto *I = dyn_cast<Instruction>(V);
    if (!I || I->getParent() != &Header || I->hasPoisonGeneratingFlags())
      return false;
    switch (I->getOpcode()) {
    case Instruction::Freeze: {
      auto *Load = dyn_cast<LoadInst>(I->getOperand(0));
      if ((Frozen && I != Frozen) || !Load || !Load->isSimple() ||
          Load->getParent() != &Header || I->getType() != Bytes)
        return false;
      Frozen = I;
      return true;
    }
    case Instruction::Add:
    case Instruction::Sub:
    case Instruction::And:
    case Instruction::Or:
    case Instruction::Xor:
    case Instruction::ICmp:
      if (!Classifier.insert(I).second)
        return true;
      return Classifier.size() <= 8 &&
             all_of(I->operands(), [&](Use &Op) { return Self(Self, Op.get()); });
    default:
      return false;
    }
  };
  if (!Match(Match, Predicate) || !Frozen)
    return;
  auto *Extend = cast<Instruction>(Reduce->getArgOperand(0));
  InstructionCost OldCost = TTI.getInstructionCost(Extend, CostKind) +
                            TTI.getInstructionCost(Reduce, CostKind);
  for (Instruction *I : Classifier) {
    if (!all_of(I->users(), [&](User *U) {
          return U == Extend || Classifier.contains(cast<Instruction>(U));
        }))
      return;
    OldCost += TTI.getInstructionCost(I, CostKind);
  }

  if (!OldCost.isValid())
    return;

  auto Evaluate = [&](auto &Self, Value *V, unsigned Byte) -> APInt {
    if (V == Frozen)
      return APInt(8, Byte);
    if (auto *C = dyn_cast<Constant>(V))
      return cast<ConstantInt>(C->getSplatValue())->getValue();
    auto *I = cast<Instruction>(V);
    APInt LHS = Self(Self, I->getOperand(0), Byte);
    APInt RHS = Self(Self, I->getOperand(1), Byte);
    switch (I->getOpcode()) {
    case Instruction::Add:
      return LHS + RHS;
    case Instruction::Sub:
      return LHS - RHS;
    case Instruction::And:
      return LHS & RHS;
    case Instruction::Or:
      return LHS | RHS;
    case Instruction::Xor:
      return LHS ^ RHS;
    case Instruction::ICmp:
      return APInt(1, ICmpInst::compare(LHS, RHS,
                                       cast<ICmpInst>(I)->getPredicate()));
    default:
      llvm_unreachable("unexpected byte classifier operation");
    }
  };
  if (Bytes != WideBytes && !Evaluate(Evaluate, Predicate, 0).isZero())
    return;
  SmallVector<uint8_t, 16> Biases;
  for (unsigned Base = 0; Base != 256; Base += 16) {
    unsigned Bits = 0;
    for (unsigned Low = 0; Low != 16; ++Low)
      Bits |= unsigned(!Evaluate(Evaluate, Predicate, Base + Low).isZero())
              << Low;
    unsigned Count = llvm::popcount(Bits);
    unsigned Prefix = (1u << Count) - 1;
    // A prefix ends at the signed transition through zero. A suffix starts
    // where addition wraps from 127 to -128.
    if (Bits == Prefix)
      Biases.push_back(-Base - Count);
    else if (Bits == Prefix << (16 - Count))
      Biases.push_back(128 - Base - (16 - Count));
    else
      return;
  }

  IRBuilder<> B(Reduce);
  auto Previous = Reduce->getPrevNode()->getIterator();
  Value *Wide = Frozen;
  if (Bytes != WideBytes) {
    // Padded lanes stay false because the predicate excludes byte zero.
    SmallVector<int, 16> PadMask{0, 1, 2, 3};
    PadMask.resize(16, 4);
    Wide = B.CreateShuffleVector(Frozen, Constant::getNullValue(Bytes),
                                 PadMask, "class.bytes");
  }
  Value *Mask = getByteCountMask(
      B, Wide, ConstantDataVector::get(Header.getContext(), Biases));
  Value *Count = B.CreateUnaryIntrinsic(Intrinsic::ctpop, Mask);
  auto *Replacement = cast<Instruction>(B.CreateZExt(Count, I64));

  // Price these instructions with their real constant operands. The scalar
  // addition and byte load are common. Also charge for materializing the
  // bias table, which can be shared by the main loop and the epilogue.
  InstructionCost NewCost =
      TTI.getMemoryOpCost(Instruction::Load, WideBytes, Align(16), 0, CostKind);
  auto FirstNew = std::next(Previous);
  for (auto It = FirstNew; It != Reduce->getIterator(); ++It)
    NewCost += TTI.getInstructionCost(&*It, CostKind);
  LLVM_DEBUG(dbgs() << "VF" << NumBytes << " byte count: bias cost " << NewCost
                    << ", range cost " << OldCost << '\n');
  if (!NewCost.isValid() || NewCost >= OldCost) {
    RecursivelyDeleteTriviallyDeadInstructions(Replacement);
    return;
  }
  SE.forgetValue(Update);
  Reduce->replaceAllUsesWith(Replacement);
  RecursivelyDeleteTriviallyDeadInstructions(
      Reduce, nullptr, nullptr, [&](Value *V) { SE.forgetValue(V); });
}

/// The original scalar count, before the vector loops change its resume values.
struct TinyByteCount {
  PHINode *IV;
  PHINode *Count;
  PHINode *Result;
  Instruction *Update;
  Value *TripCount;
  CondBrInst *ZeroGuard;
  bool CanUnrollRemainder;
  SmallVector<Instruction *, 9> Body;

  static std::optional<TinyByteCount>
  get(Loop &L, const LoopVectorizationLegality &Legal);

  void redirectBypass(Loop &L, BasicBlock &Entry, DominatorTree &DT,
                      ScalarEvolution &SE, LoopInfo &LI,
                      const TargetTransformInfo &TTI,
                      TTI::TargetCostKind CostKind);

  bool replaceVectorRemainder(Loop &ScalarTail, BasicBlock &Entry,
                              DominatorTree &DT, ScalarEvolution &SE,
                              LoopInfo &LI, const TargetTransformInfo &TTI,
                              TTI::TargetCostKind CostKind);

  void enableBoundedRemainderUnroll(Loop &L, ScalarEvolution &SE);
};
} // namespace

std::optional<TinyByteCount>
TinyByteCount::get(Loop &L, const LoopVectorizationLegality &Legal) {
  using namespace PatternMatch;
  BasicBlock *Header = L.getHeader();
  const Function &F = *Header->getParent();
  if (L.getParentLoop() || L.getNumBlocks() != 1 || F.hasProfileData() ||
      F.hasOptSize() || F.hasFnAttribute(Attribute::SanitizeMemory) ||
      F.hasFnAttribute(Attribute::SanitizeMemTag) ||
      !hasSingleElement(Legal.getReductionVars()))
    return std::nullopt;
  BasicBlock *Preheader = L.getLoopPreheader();
  BasicBlock *Guard = Preheader ? Preheader->getSinglePredecessor() : nullptr;
  if (Guard != &F.getEntryBlock() ||
      &Preheader->front() != Preheader->getTerminator())
    return std::nullopt;
  auto *ZeroGuard = dyn_cast<CondBrInst>(Guard->getTerminator());
  auto *Latch = dyn_cast<CondBrInst>(Header->getTerminator());
  PHINode *IV = L.getCanonicalInductionVariable();
  if (!IV || !Latch || !ZeroGuard || hasBranchWeightMD(*ZeroGuard) ||
      hasBranchWeightMD(*Latch) || ZeroGuard->getSuccessor(1) != Preheader ||
      Latch->getSuccessor(1) != Header)
    return std::nullopt;
  BasicBlock *Exit = Latch->getSuccessor(0);
  BasicBlock *ZeroExit = ZeroGuard->getSuccessor(0);
  auto &Reduction = *Legal.getReductionVars().begin();
  PHINode *Count = Reduction.first;
  Instruction *Update = Reduction.second.getLoopExitInstr();
  Value *Step = IV->getIncomingValueForBlock(Header);
  Value *TripCount = nullptr;
  auto *ExitBranch = dyn_cast<UncondBrInst>(Exit->getTerminator());
  if (!ExitBranch || ExitBranch->getSuccessor() != ZeroExit ||
      !isa<ReturnInst>(ZeroExit->getTerminator()) ||
      !hasSingleElement(Exit->phis()) ||
      !match(Step, m_c_Add(m_Specific(IV), m_One())) ||
      !match(Count->getIncomingValueForBlock(Preheader), m_ZeroInt()) ||
      !match(Latch->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_EQ, m_Specific(Step),
                            m_Value(TripCount))) ||
      !isa<Argument>(TripCount) ||
      !cast<Argument>(TripCount)->hasAttribute(Attribute::NoUndef) ||
      TripCount->getType()->getIntegerBitWidth() < 3 ||
      !match(ZeroGuard->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_EQ, m_Specific(TripCount),
                            m_ZeroInt())))
    return std::nullopt;
  PHINode *Result = &*Exit->phis().begin();
  if (Result->getIncomingValueForBlock(Header) != Update)
    return std::nullopt;

  bool CanUnrollRemainder = !hasRemainderUnrollDirective(L) &&
                           !findOptionMDForLoop(&L, "llvm.loop.estimated_trip_count");
  TinyByteCount Tiny{IV, Count, Result, Update, TripCount, ZeroGuard,
                     CanUnrollRemainder, {}};
  for (Instruction &I : *Header) {
    if (&I == IV || &I == Count || &I == Step || &I == Latch ||
        &I == Latch->getCondition() || isa<DbgInfoIntrinsic>(I))
      continue;
    if (auto *Load = dyn_cast<LoadInst>(&I)) {
      if (!Load->isSimple() || mustSuppressSpeculation(*Load))
        return std::nullopt;
    } else if (!isa<GetElementPtrInst, ICmpInst, ZExtInst, TruncInst>(I) &&
               !I.isBitwiseLogicOp() && I.getOpcode() != Instruction::Add)
      return std::nullopt;
    if (Tiny.Body.size() == 9 || is_contained(I.operands(), Step) ||
        is_contained(I.operands(), Latch->getCondition()))
      return std::nullopt;
    Tiny.Body.push_back(&I);
  }
  if (!is_contained(Tiny.Body, Update))
    return std::nullopt;
  return Tiny;
}

void TinyByteCount::redirectBypass(Loop &L, BasicBlock &Entry, DominatorTree &DT,
                                  ScalarEvolution &SE, LoopInfo &LI,
                                  const TargetTransformInfo &TTI,
                                  TTI::TargetCostKind CostKind) {
  using namespace PatternMatch;
  BasicBlock *ScalarPH = L.getLoopPreheader();
  auto *Bypass = dyn_cast<CondBrInst>(Entry.getTerminator());
  BasicBlock *Guard = ZeroGuard->getParent();
  if (!ScalarPH || !Bypass || Bypass->getSuccessor(0) != ScalarPH ||
      !ScalarPH->hasNPredecessorsOrMore(2) ||
      Entry.getSinglePredecessor() != Guard ||
      ZeroGuard->getSuccessor(1) != &Entry ||
      !match(Bypass->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_ULT, m_Specific(TripCount),
                            m_SpecificInt(4))))
    return;

  auto *Minimum = cast<ICmpInst>(Bypass->getCondition());
  if (Minimum->getParent() != &Entry || &Entry.front() != Minimum ||
      Minimum->getNextNode() != Bypass)
    return;
  for (Instruction *Inst : Body)
    for (Value *Operand : Inst->operands())
      if (auto *Def = dyn_cast<Instruction>(Operand))
        if (Def->getParent() != L.getHeader() && !DT.dominates(Def, ZeroGuard))
          return;

  auto StartsAtZero = [&](PHINode *Phi) {
    Value *Start = Phi->getIncomingValueForBlock(ScalarPH);
    if (auto *Merge = dyn_cast<PHINode>(Start);
        Merge && Merge->getParent() == ScalarPH)
      Start = Merge->getIncomingValueForBlock(&Entry);
    return match(Start, m_ZeroInt());
  };
  if (!StartsAtZero(IV) || !StartsAtZero(Count))
    return;

  BasicBlock *Exit = Result->getParent();
  BasicBlock *ZeroExit = ZeroGuard->getSuccessor(0);
  Function *F = Entry.getParent();
  SE.forgetLcssaPhiWithNewPredecessor(&L, Result);
  SE.forgetTopmostLoop(&L);
  SE.forgetBlockAndLoopDispositions();

  // The zero check moves to the existing less-than-four bypass. For a
  // nonzero trip count the ladder only executes reached scalar iterations.
  BasicBlock *TinyEntry =
      BasicBlock::Create(F->getContext(), "scalar.tiny", F, &Entry);
  BasicBlock *Steps[3];
  for (BasicBlock *&BB : Steps)
    BB = BasicBlock::Create(F->getContext(), "scalar.tiny.step", F, &Entry);
  IRBuilder<>(TinyEntry).CreateCondBr(ZeroGuard->getCondition(), ZeroExit,
                                     Steps[0]);
  for (PHINode &Phi : ZeroExit->phis())
    Phi.replaceIncomingBlockWith(Guard, TinyEntry);

  Value *Partial = ConstantInt::get(Count->getType(), 0);
  SmallVector<DominatorTree::UpdateType, 10> Updates = {
      {DominatorTree::Delete, Guard, ZeroExit},
      {DominatorTree::Delete, &Entry, ScalarPH},
      {DominatorTree::Insert, Guard, TinyEntry},
      {DominatorTree::Insert, TinyEntry, ZeroExit},
      {DominatorTree::Insert, TinyEntry, Steps[0]},
  };
  for (unsigned I = 0; I != std::size(Steps); ++I) {
    IRBuilder<> Builder(Steps[I]);
    ValueToValueMapTy Map;
    Map[IV] = ConstantInt::get(IV->getType(), I);
    Map[Count] = Partial;
    for (Instruction *Inst : Body) {
      Instruction *Copy = Inst->clone();
      Copy->dropUnknownNonDebugMetadata();
      RemapInstruction(Copy, Map,
                       RF_IgnoreMissingLocals | RF_NoModuleLevelChanges);
      Builder.Insert(Copy, Inst->getName());
      Map[Inst] = Copy;
    }
    Partial = Map[Update];
    Result->addIncoming(Partial, Steps[I]);
    Updates.push_back({DominatorTree::Insert, Steps[I], Exit});
    if (I + 1 == std::size(Steps)) {
      Builder.CreateBr(Exit);
    } else {
      Value *Done = Builder.CreateICmpEQ(
          TripCount, ConstantInt::get(TripCount->getType(), I + 1));
      Builder.CreateCondBr(Done, Exit, Steps[I + 1]);
      Updates.push_back({DominatorTree::Insert, Steps[I], Steps[I + 1]});
    }
  }

  Minimum->moveBefore(ZeroGuard->getIterator());
  ZeroGuard->setCondition(Minimum);
  ZeroGuard->setSuccessor(0, TinyEntry);
  ScalarPH->removePredecessor(&Entry, /*KeepOneInputPHIs=*/true);
  BasicBlock *VectorEntry = Bypass->getSuccessor(1);
  IRBuilder<>(Bypass).CreateBr(VectorEntry);
  Bypass->eraseFromParent();
  DT.applyUpdates(Updates);
  // The full replacement erases L. Bound the original scalar remainder
  // only when the replacement cannot be applied.
  if (CanUnrollRemainder &&
      !replaceVectorRemainder(L, *VectorEntry, DT, SE, LI, TTI, CostKind))
    enableBoundedRemainderUnroll(L, SE);
}

/// Replace the vector and scalar remainders with an in-bounds window
/// covering the uncounted bytes. On success both original loops are erased.
bool TinyByteCount::replaceVectorRemainder(
    Loop &ScalarTail, BasicBlock &Entry, DominatorTree &DT,
    ScalarEvolution &SE, LoopInfo &LI, const TargetTransformInfo &TTI,
    TTI::TargetCostKind CostKind) {
  using namespace PatternMatch;
  auto *EntryBranch = dyn_cast<CondBrInst>(Entry.getTerminator());
  if (!EntryBranch ||
      EntryBranch->getSuccessor(0) == EntryBranch->getSuccessor(1) ||
      !match(EntryBranch->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_ULT, m_Specific(TripCount),
                            m_SpecificInt(16))))
    return false;

  BasicBlock *Preheader = EntryBranch->getSuccessor(0);
  BasicBlock *Header = Preheader->getSingleSuccessor();
  Loop *Epilogue = Header ? LI.getLoopFor(Header) : nullptr;
  if (!Epilogue || Epilogue == &ScalarTail || Epilogue->getHeader() != Header ||
      Epilogue->getParentLoop() || Epilogue->getNumBlocks() != 1 ||
      Epilogue->getLoopPreheader() != Preheader ||
      Epilogue->getLoopLatch() != Header ||
      !Preheader->hasNPredecessors(2) ||
      !Header->getDataLayout().isLittleEndian() ||
      !hasNItems(Header->phis(), 2))
    return false;

  BasicBlock *Middle = Epilogue->getUniqueExitBlock();
  auto *MiddleBranch = Middle ? dyn_cast<CondBrInst>(Middle->getTerminator())
                              : nullptr;
  BasicBlock *Exit = Result->getParent();
  if (!MiddleBranch || !hasSingleElement(Exit->phis()) ||
      MiddleBranch->getSuccessor(0) != Exit ||
      MiddleBranch->getSuccessor(1) == Exit ||
      Middle->getSinglePredecessor() != Header || !Middle->phis().empty())
    return false;

  auto *I8 = Type::getInt8Ty(Header->getContext());
  IntrinsicInst *Shuffle = nullptr;
  LoadInst *Input = nullptr;
  for (Instruction &I : *Header) {
    if (auto *Load = dyn_cast<LoadInst>(&I)) {
      if (Input || !Load->isSimple() ||
          Load->getType() != FixedVectorType::get(I8, 4))
        return false;
      Input = Load;
    } else if (auto *II = dyn_cast<IntrinsicInst>(&I);
               II && II->getIntrinsicID() == Intrinsic::vector_shuffle) {
      if (Shuffle)
        return false;
      Shuffle = II;
    }
  }

  Value *Wide = nullptr;
  if (!Input || !Shuffle ||
      !match(Shuffle->getArgOperand(1), m_LShr(m_Value(Wide), m_SpecificInt(4))))
    return false;
  auto *Pad = dyn_cast<ShuffleVectorInst>(Wide);
  if (!Pad || !match(Pad->getOperand(0), m_Freeze(m_Specific(Input))))
    return false;
  auto *Biases = dyn_cast<ConstantDataVector>(Shuffle->getArgOperand(0));
  auto *Pointer = dyn_cast<GetElementPtrInst>(Input->getPointerOperand());
  if (!Biases || Biases->getType() != FixedVectorType::get(I8, 16) ||
      (Biases->getElementAsInteger(0) & 0x80) || !Pointer ||
      Pointer->getNumIndices() != 1 ||
      !Pointer->getSourceElementType()->isIntegerTy(8) ||
      !isa<Argument>(Pointer->getPointerOperand()) ||
      Header->getDataLayout().getIndexTypeSizeInBits(Pointer->getType()) !=
          TripCount->getType()->getIntegerBitWidth())
    return false;

  auto *Index = dyn_cast<PHINode>(Pointer->getOperand(1));
  if (!Index || Index->getParent() != Header ||
      Index->getBasicBlockIndex(Preheader) < 0)
    return false;
  PHINode *Total = &*Header->phis().begin();
  if (Total == Index)
    Total = cast<PHINode>(Total->getNextNode());
  if (Total->getType() != Result->getType() ||
      Total->getBasicBlockIndex(Header) < 0 ||
      Total->getBasicBlockIndex(Preheader) < 0 ||
      Result->getBasicBlockIndex(Middle) < 0 ||
      Result->getIncomingValueForBlock(Middle) !=
          Total->getIncomingValueForBlock(Header))
    return false;
  Value *InitialTotal = Total->getIncomingValueForBlock(Preheader);
  auto *Start = dyn_cast<PHINode>(Index->getIncomingValueForBlock(Preheader));
  if (!Start || Start->getParent() != Preheader ||
      Start->getNumIncomingValues() != 2 ||
      Start->getBasicBlockIndex(&Entry) < 0 ||
      !match(Start->getIncomingValueForBlock(&Entry), m_ZeroInt()))
    return false;
  // Entry reaches the cleanup with 4–15 bytes. The other incoming edge
  // passes n & 15 bytes after the main loop.
  unsigned MainStartIndex = Start->getIncomingBlock(0) == &Entry ? 1 : 0;
  BasicBlock *Bypass = Start->getIncomingBlock(MainStartIndex);
  Value *MainStart = Start->getIncomingValue(MainStartIndex);
  auto *Gate = dyn_cast<CondBrInst>(Bypass->getTerminator());
  Value *Remainder = nullptr;
  if (!Gate || Gate->getSuccessor(1) != Preheader ||
      Gate->getSuccessor(0) == Preheader ||
      !match(MainStart, m_Sub(m_Specific(TripCount), m_Value(Remainder))) ||
      !match(Remainder, m_c_And(m_Specific(TripCount), m_SpecificInt(15))) ||
      !match(Gate->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_ULT, m_Specific(Remainder),
                            m_SpecificInt(4))))
    return false;

  // Check the incoming edges before looking up their PHI operands.
  BasicBlock *ScalarPH = ScalarTail.getLoopPreheader();
  BasicBlock *ScalarHeader = ScalarTail.getHeader();
  BasicBlock *MainMiddle = Bypass->getSinglePredecessor();
  auto *MainBranch = MainMiddle
                         ? dyn_cast<CondBrInst>(MainMiddle->getTerminator())
                         : nullptr;
  if (!ScalarPH || !MainBranch || MainBranch->getSuccessor(0) != Exit ||
      MainBranch->getSuccessor(1) != Bypass ||
      !DT.dominates(BasicBlockEdge(&Entry, EntryBranch->getSuccessor(1)),
                    MainMiddle) ||
      !match(MainBranch->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_EQ, m_Specific(TripCount),
                            m_Specific(MainStart))) ||
      Gate->getSuccessor(0) != ScalarPH ||
      MiddleBranch->getSuccessor(1) != ScalarPH ||
      !ScalarPH->hasNPredecessors(2) || ScalarTail.getNumBlocks() != 1 ||
      ScalarTail.getLoopLatch() != ScalarHeader ||
      ScalarTail.getUniqueExitBlock() != Exit)
    return false;

  auto *MergeTotal = dyn_cast<PHINode>(InitialTotal);
  if (!MergeTotal || MergeTotal->getParent() != Preheader ||
      MergeTotal->getBasicBlockIndex(Bypass) < 0 ||
      Result->getBasicBlockIndex(MainMiddle) < 0 ||
      Result->getBasicBlockIndex(ScalarHeader) < 0 ||
      Result->getIncomingValueForBlock(ScalarHeader) != Update)
    return false;
  Value *MainTotal = Result->getIncomingValueForBlock(MainMiddle);
  if (MergeTotal->getIncomingValueForBlock(Bypass) != MainTotal)
    return false;

  // Each live-out of the deleted blocks must be carried on a deleted edge.
  BasicBlock *Dead[] = {Header, Middle, ScalarPH, ScalarHeader};
  for (BasicBlock *BB : Dead)
    for (Instruction &I : *BB) {
      if (I.mayHaveSideEffects())
        return false;
      for (Use &U : I.uses()) {
        auto *User = cast<Instruction>(U.getUser());
        if (is_contained(Dead, User->getParent()))
          continue;
        auto *Phi = dyn_cast<PHINode>(User);
        if (!Phi || !is_contained(Dead, Phi->getIncomingBlock(U)))
          return false;
      }
    }

  auto LoadCost = [&](unsigned Width) {
    return TTI.getMemoryOpCost(Instruction::Load, FixedVectorType::get(I8, Width),
                               Align(1), Pointer->getPointerAddressSpace(),
                               CostKind);
  };
  // Two windows replace up to three narrow loads and evaluations. Avoid
  // the expansion on targets where a window load has a larger lowering cost.
  InstructionCost Four = LoadCost(4);
  InstructionCost Eight = LoadCost(8);
  if (!Four.isValid() || !Eight.isValid() || !LoadCost(16).isValid() ||
      Eight > Four)
    return false;

  Function *F = Header->getParent();
  BasicBlock *Load4 = BasicBlock::Create(F->getContext(), "vec.tail.load4",
                                        F, Header);
  BasicBlock *Load8 = BasicBlock::Create(F->getContext(), "vec.tail.load8",
                                        F, Header);
  BasicBlock *Finish = BasicBlock::Create(F->getContext(), "vec.tail.finish",
                                         F, Header);
  SE.forgetTopmostLoop(Epilogue);
  SE.forgetTopmostLoop(&ScalarTail);
  for (PHINode &Phi : Preheader->phis())
    SE.forgetValue(&Phi);
  for (BasicBlock *Succ : successors(Middle))
    for (PHINode &Phi : Succ->phis())
      SE.forgetValue(&Phi);
  SE.forgetBlockAndLoopDispositions();

  auto *TripTy = cast<IntegerType>(TripCount->getType());
  Instruction *OldBranch = Preheader->getTerminator();
  IRBuilder<> B(OldBranch);
  auto *Byte = B.getInt8Ty();
  Value *Src = Pointer->getPointerOperand();
  Value *First = B.CreateGEP(Byte, Src, Start);
  // The remainder is 4–15 bytes, so bit 3 selects the load width.
  Value *WideTail = B.CreateAnd(TripCount, ConstantInt::get(TripTy, 8));
  B.CreateCondBr(B.CreateIsNull(WideTail), Load4, Load8);
  OldBranch->eraseFromParent();

  B.SetInsertPoint(Finish);
  auto *Combined = B.CreatePHI(FixedVectorType::get(Byte, 16), 2);
  auto LoadWindows = [&](BasicBlock *BB, unsigned Width) {
    IRBuilder<> LoadBuilder(BB);
    auto *Half = FixedVectorType::get(Byte, Width);
    Value *TailIndex = LoadBuilder.CreateSub(
        TripCount, ConstantInt::get(TripTy, Width));
    auto *Head = LoadBuilder.CreateAlignedLoad(Half, First, Align(1));
    auto *Tail = LoadBuilder.CreateAlignedLoad(
        Half, LoadBuilder.CreateGEP(Byte, Src, TailIndex), Align(1));
    SmallVector<int, 16> Concat;
    for (unsigned I = 0; I != 2 * Width; ++I)
      Concat.push_back(I);
    Value *Windows = LoadBuilder.CreateShuffleVector(
        LoadBuilder.CreateFreeze(Tail), LoadBuilder.CreateFreeze(Head), Concat);
    if (Width == 4) {
      Concat.resize(16, 8);
      Windows = LoadBuilder.CreateShuffleVector(
          Windows, Constant::getNullValue(Windows->getType()), Concat);
    }
    Combined->addIncoming(Windows, BB);
    LoadBuilder.CreateBr(Finish);
  };
  LoadWindows(Load4, 4);
  LoadWindows(Load8, 8);

  // Every tail-window byte contributes. Of the head window, only its first
  // Length - Width bytes precede the start of the tail. Thus the valid lanes
  // are precisely the low Length lanes after putting the tail first.
  Value *Mask =
      B.CreateZExt(getByteCountMask(B, Combined, Biases), B.getInt32Ty());
  Value *CountBits = B.CreateAnd(B.CreateZExtOrTrunc(TripCount, B.getInt32Ty()),
                                B.getInt32(15), "vec.tail.length");
  Value *Valid =
      B.CreateSub(B.CreateShl(B.getInt32(1), CountBits), B.getInt32(1));
  Value *Selected = B.CreateAnd(Mask, Valid);
  Value *Amount = B.CreateZExt(B.CreateUnaryIntrinsic(Intrinsic::ctpop, Selected),
                              Total->getType());
  Result->addIncoming(B.CreateAdd(InitialTotal, Amount), Finish);
  B.CreateBr(Exit);

  // The main loop has already counted n & -16 bytes. Its exact-multiple
  // exit bypasses this block; otherwise the last 16-byte window is in
  // bounds and only its highest n & 15 lanes remain to be counted.
  B.SetInsertPoint(Gate);
  Value *LastOffset = B.CreateSub(TripCount, ConstantInt::get(TripTy, 16));
  Value *LastPtr = B.CreateGEP(Byte, Src, LastOffset);
  auto *Last = B.CreateAlignedLoad(FixedVectorType::get(Byte, 16),
                                   LastPtr, Align(1));
  Value *LastMask =
      B.CreateZExt(getByteCountMask(B, B.CreateFreeze(Last), Biases),
                   B.getInt32Ty());
  Value *Shift = B.CreateSub(B.getInt32(16),
                            B.CreateZExtOrTrunc(Remainder, B.getInt32Ty()));
  Value *LastCount = B.CreateZExt(
      B.CreateUnaryIntrinsic(Intrinsic::ctpop, B.CreateLShr(LastMask, Shift)),
      Total->getType());
  Result->addIncoming(B.CreateAdd(MainTotal, LastCount), Bypass);
  Preheader->removePredecessor(Bypass, /*KeepOneInputPHIs=*/true);
  B.CreateBr(Exit);
  Gate->eraseFromParent();

  DT.applyUpdates({{DominatorTree::Delete, Preheader, Header},
                   {DominatorTree::Insert, Preheader, Load4},
                   {DominatorTree::Insert, Preheader, Load8},
                   {DominatorTree::Insert, Load4, Finish},
                   {DominatorTree::Insert, Load8, Finish},
                   {DominatorTree::Insert, Finish, Exit},
                   {DominatorTree::Delete, Bypass, ScalarPH},
                   {DominatorTree::Delete, Bypass, Preheader},
                   {DominatorTree::Insert, Bypass, Exit}});
  LI.erase(Epilogue);
  LI.erase(&ScalarTail);
  DomTreeUpdater DTU(DT, DomTreeUpdater::UpdateStrategy::Eager);
  DeleteDeadBlocks(Dead, &DTU, /*KeepOneInputPHIs=*/true);
  return true;
}

/// Expose the scalar loop's bound to the unroller without changing its address
/// induction or the tiny path. Validate both incoming paths to the remainder.
void TinyByteCount::enableBoundedRemainderUnroll(Loop &L, ScalarEvolution &SE) {
  using namespace PatternMatch;
  BasicBlock *Header = L.getHeader();
  BasicBlock *Preheader = L.getLoopPreheader();
  auto *Latch = dyn_cast<CondBrInst>(Header->getTerminator());
  Value *NextIV = IV->getIncomingValueForBlock(Header);
  if (!Preheader || !Latch || Latch->getSuccessor(1) != Header ||
      hasRemainderUnrollDirective(L, /*AllowRuntimeDisable=*/true) ||
      !match(NextIV, m_c_Add(m_Specific(IV), m_One())) ||
      !match(Latch->getCondition(),
             m_SpecificICmp(ICmpInst::ICMP_EQ, m_Specific(NextIV),
                            m_Specific(TripCount))))
    return;

  auto *Start = dyn_cast<PHINode>(IV->getIncomingValueForBlock(Preheader));
  if (!Start || Start->getParent() != Preheader ||
      Start->getNumIncomingValues() != 2)
    return;

  bool HasMainExit = false, HasEpilogueExit = false;
  for (unsigned I = 0; I != Start->getNumIncomingValues(); ++I) {
    BasicBlock *Pred = Start->getIncomingBlock(I);
    auto *Branch = dyn_cast<CondBrInst>(Pred->getTerminator());
    Value *Rounded = Start->getIncomingValue(I);
    Value *Remainder;
    if (!Branch ||
        !match(Rounded, m_Sub(m_Specific(TripCount), m_Value(Remainder))))
      return;

    auto EnterIfNonzeroRemainder = [&](CondBrInst *Check, BasicBlock *Dest) {
      return Check && Check->getSuccessor(1) == Dest &&
             Check->getSuccessor(0) != Dest &&
             match(Check->getCondition(),
                   m_SpecificICmp(ICmpInst::ICMP_EQ, m_Specific(TripCount),
                                  m_Specific(Rounded)));
    };
    if (match(Remainder, m_c_And(m_Specific(TripCount), m_SpecificInt(3))) &&
        EnterIfNonzeroRemainder(Branch, Preheader)) {
      HasEpilogueExit = true;
      continue;
    }

    // At the main exit, the remainder is nonzero (the middle block's check)
    // and less than four (the check that bypasses the vector epilogue).
    BasicBlock *MainMiddle = Pred->getSinglePredecessor();
    if (!match(Remainder, m_c_And(m_Specific(TripCount), m_SpecificInt(15))) ||
        Branch->getSuccessor(0) != Preheader ||
        Branch->getSuccessor(1) == Preheader ||
        !match(Branch->getCondition(),
               m_SpecificICmp(ICmpInst::ICMP_ULT, m_Specific(Remainder),
                              m_SpecificInt(4))) ||
        !MainMiddle ||
        !EnterIfNonzeroRemainder(
            dyn_cast<CondBrInst>(MainMiddle->getTerminator()), Pred))
      return;
    HasMainExit = true;
  }
  if (!HasMainExit || !HasEpilogueExit)
    return;

  SE.forgetLoop(&L);
  auto *Ty = cast<IntegerType>(TripCount->getType());
  IRBuilder<> PreheaderBuilder(Preheader->getTerminator());
  Value *Length = PreheaderBuilder.CreateAnd(TripCount, ConstantInt::get(Ty, 3),
                                              "tail.length");
  auto *Step = PHINode::Create(Ty, 2, "tail.step", Header->getFirstNonPHIIt());
  Step->addIncoming(ConstantInt::get(Ty, 0), Preheader);
  IRBuilder<> Builder(Latch);
  Value *Next = Builder.CreateNUWAdd(Step, ConstantInt::get(Ty, 1), "tail.next");
  Step->addIncoming(Next, Header);
  Latch->setCondition(Builder.CreateICmpUGE(Next, Length, "tail.done"));

  // Allow the unroller to use the proven upper bound. Do not force unrolling,
  // so that a pipeline with unrolling disabled still retains the loop.
  LLVMContext &Ctx = Header->getContext();
  L.setLoopID(makePostTransformationMetadata(
      Ctx, L.getLoopID(), {"llvm.loop.unroll.runtime.disable"}, {}));
}

DenseMap<const SCEV *, Value *> LoopVectorizationPlanner::executePlan(
    ElementCount BestVF, unsigned BestUF, VPlan &BestVPlan,
    bool HasRuntimeChecks, EpilogueVectorizationKind EpilogueVecKind,
    MutableArrayRef<VPBasicBlock *> TrackedBlocks) {
  assert(BestVPlan.hasVF(BestVF) &&
         "Trying to execute plan with unsupported VF");
  assert(BestVPlan.hasUF(BestUF) &&
         "Trying to execute plan with unsupported UF");
  if (BestVPlan.hasEarlyExit())
    ++LoopsEarlyExitVectorized;

  // Compute before unrolling, as getEffectiveVF needs the symbolic UF.
  ElementCount EffectiveVF = BestVPlan.getEffectiveVF(BestVF);

  RUN_VPLAN_PASS(VPlanTransforms::replaceWideCanonicalIVWithWideIV, BestVPlan,
                 *PSE.getSE(), TTI, Config.CostKind, BestVF, BestUF);
  if (TTI.hasMultiVectorLoadStore(
          BestUF, BestVPlan.hasTailFolded()
                      ? TargetTransformInfo::MaskSource::ActiveLaneMask
                      : TargetTransformInfo::MaskSource::None))
    RUN_VPLAN_PASS(VPlanTransforms::widenMemoryAccessesByUF, BestVPlan, BestVF,
                   BestUF, TTI);
  // TODO: Move to VPlan transform stage once the transition to the VPlan-based
  // cost model is complete for better cost estimates.
  RUN_VPLAN_PASS(VPlanTransforms::unrollByUF, BestVPlan, BestUF);
  RUN_VPLAN_PASS(VPlanTransforms::materializeUnpacks, BestVPlan);
  RUN_VPLAN_PASS(VPlanTransforms::materializeBroadcasts, BestVPlan);
  RUN_VPLAN_PASS(VPlanTransforms::replicateByVF, BestVPlan, BestVF);
  bool HasBranchWeights =
      hasBranchWeightMD(*OrigLoop->getLoopLatch()->getTerminator());
  if (HasBranchWeights) {
    std::optional<unsigned> VScale = Config.getVScaleForTuning();
    RUN_VPLAN_PASS(VPlanTransforms::addBranchWeightToMiddleTerminator,
                   BestVPlan, BestVF, VScale);
  }

  if (vputils::findIncomingAliasMask(BestVPlan)) {
    assert(BestVPlan.hasTailFolded() && "Expected tail folding to be enabled");
    RUN_VPLAN_PASS(VPlanTransforms::materializeAliasMaskCheckBlock, BestVPlan,
                   *Legal->getRuntimePointerChecking()->getDiffChecks(),
                   *PSE.getSE(), HasBranchWeights);
    ++LoopsPartialAliasVectorized;
  }

  // Retrieving VectorPH now when it's easier while VPlan still has Regions.
  VPBasicBlock *VectorPH = cast<VPBasicBlock>(BestVPlan.getVectorPreheader());

  RUN_VPLAN_PASS(VPlanTransforms::materializeConstantVectorTripCount, BestVPlan,
                 BestVF, BestUF, PSE);
  RUN_VPLAN_PASS(VPlanTransforms::optimizeForVFAndUF, BestVPlan, BestVF, BestUF,
                 PSE);
  RUN_VPLAN_PASS(VPlanTransforms::combineRecipes, BestVPlan);
  // Check if scalar epilogue is required, before simplifying constant branches.
  const bool RequiresScalarEpilogue = BestVPlan.requiresScalarEpilogue();
  if (EpilogueVecKind == EpilogueVectorizationKind::None)
    RUN_VPLAN_PASS(VPlanTransforms::removeBranchOnConst, BestVPlan,
                   /*OnlyLatches=*/false);
  RUN_VPLAN_PASS(VPlanTransforms::removeDeadRecipes, BestVPlan);

  RUN_VPLAN_PASS(VPlanTransforms::convertToConcreteRecipes, BestVPlan);
  // Convert the exit condition to AVLNext == 0 for EVL tail folded loops.
  RUN_VPLAN_PASS(VPlanTransforms::convertEVLExitCond, BestVPlan);
  // Regions are dissolved after optimizing for VF and UF, which completely
  // removes unneeded loop regions first.
  const bool HasTailFolded = BestVPlan.hasTailFolded();
  RUN_VPLAN_PASS(VPlanTransforms::dissolveLoopRegions, BestVPlan);
  // Expand BranchOnTwoConds after dissolution, when latch has direct access to
  // its successors.
  RUN_VPLAN_PASS(VPlanTransforms::expandBranchOnTwoConds, BestVPlan);
  // Convert loops with variable-length stepping after regions are dissolved.
  RUN_VPLAN_PASS(VPlanTransforms::convertToVariableLengthStep, BestVPlan);
  // Remove dead back-edges for single-iteration loops with BranchOnCond(true).
  // Only process loop latches to avoid removing edges from the middle block,
  // which may be needed for epilogue vectorization.
  RUN_VPLAN_PASS(VPlanTransforms::removeBranchOnConst, BestVPlan,
                 /*OnlyLatches=*/true);
  std::optional<uint64_t> MaxRuntimeStep = getMaxRuntimeElementCount(
      BestVF * BestUF, *OrigLoop->getHeader()->getParent());

  assert((LI->getUniqueLatchExitBlock(*OrigLoop) || RequiresScalarEpilogue) &&
         "loops not exiting via the latch without required epilogue?");
  RUN_VPLAN_PASS(VPlanTransforms::materializeVectorTripCount, BestVPlan,
                 VectorPH, HasTailFolded, RequiresScalarEpilogue,
                 &BestVPlan.getVFxUF(), MaxRuntimeStep);
  RUN_VPLAN_PASS(VPlanTransforms::materializeFactors, BestVPlan, VectorPH,
                 BestVF);
  // Limit expansions to VPInstruction to when not vectorizing the epilogue.
  // Currently this code path still relies on code re-using SCEVs expanded
  // directly to IR instructions.
  if (EpilogueVecKind == EpilogueVectorizationKind::None)
    RUN_VPLAN_PASS(VPlanTransforms::expandSCEVsToVPInstructions, BestVPlan,
                   *PSE.getSE());
  RUN_VPLAN_PASS(VPlanTransforms::cse, BestVPlan, VPDominatorTree(BestVPlan));
  RUN_VPLAN_PASS(VPlanTransforms::combineRecipes, BestVPlan);
  // Removing branches and incoming values may expose additional simplification
  // opportunities.
  if (RUN_VPLAN_PASS(VPlanTransforms::removeBranchOnConst, BestVPlan,
                     /*OnlyLatches=*/EpilogueVecKind !=
                         EpilogueVectorizationKind::None))
    RUN_VPLAN_PASS(VPlanTransforms::combineRecipes, BestVPlan);
  RUN_VPLAN_PASS(VPlanTransforms::simplifyKnownEVL, BestVPlan, BestVF, PSE);
  if (BestVPlan.getEntry()->getSingleSuccessor() ==
      BestVPlan.getScalarPreheader()) {
    // TODO: The vector loop would be dead, should not even try to vectorize.
    ORE->emit([&]() {
      return OptimizationRemarkAnalysis(DEBUG_TYPE, "VectorizationDead",
                                        OrigLoop->getStartLoc(),
                                        OrigLoop->getHeader())
             << "Created vector loop never executes due to insufficient trip "
                "count.";
    });
    return DenseMap<const SCEV *, Value *>();
  }

  // 0. Generate SCEV-dependent code in the entry, including TripCount, before
  // making any changes to the CFG.
  DenseMap<const SCEV *, Value *> ExpandedSCEVs =
      RUN_VPLAN_PASS(VPlanTransforms::expandSCEVs, BestVPlan, *PSE.getSE());

  // Perform the actual loop transformation.
  IRBuilder<> Builder(PSE.getSE()->getModule());
  VPTransformState State(&TTI, BestVF, LI, DT, Legal->getAssumptionCache(),
                         Builder, &BestVPlan, OrigLoop->getParentLoop());

#ifdef EXPENSIVE_CHECKS
  assert(DT->verify(DominatorTree::VerificationLevel::Fast));
#endif

  // 1. Create the scalar preheader; all other blocks are created during VPlan
  // execution.
  State.CFG.PrevBB = OrigLoop->getLoopPreheader();
  assert(State.CFG.PrevBB && "Invalid loop structure");
  BasicBlock *ScalarPHBB = SplitBlock(
      State.CFG.PrevBB, State.CFG.PrevBB->getTerminator(), DT, LI, nullptr,
      EpilogueVecKind == EpilogueVectorizationKind::Epilogue
          ? "vec.epilog.scalar.ph"
          : "scalar.ph");
  if (VPBasicBlock *ScalarPH = BestVPlan.getScalarPreheader())
    replaceVPBBWithIRVPBB(ScalarPH, ScalarPHBB, &BestVPlan);
  RUN_VPLAN_PASS(VPlanTransforms::removeDeadRecipes, BestVPlan);

  assert(verifyVPlanIsValid(BestVPlan) && "final VPlan is invalid");

  // After vectorization, the exit blocks of the original loop will have
  // additional predecessors. Invalidate SCEVs for the exit phis in case SE
  // looked through single-entry phis.
  ScalarEvolution &SE = *PSE.getSE();
  for (VPIRBasicBlock *Exit : BestVPlan.getExitBlocks()) {
    if (!Exit->hasPredecessors())
      continue;
    for (VPRecipeBase &PhiR : Exit->phis())
      SE.forgetLcssaPhiWithNewPredecessor(OrigLoop,
                                          &cast<VPIRPhi>(PhiR).getIRPhi());
  }

  // Query whether the target wants loops it vectorizes to remain eligible for
  // runtime unrolling. Do this here, on the original loop and before its SCEV
  // is forgotten below.
  TargetTransformInfo::UnrollingPreferences UP;
  TTI.getUnrollingPreferences(OrigLoop, SE, UP, ORE);
  bool UnrollVectorizedLoop = UP.UnrollVectorizedLoop;

  //===------------------------------------------------===//
  //
  // Notice: any optimization or new instruction that go
  // into the code below should also be implemented in
  // the cost-model.
  //
  //===------------------------------------------------===//

  // Retrieve loop information before executing the plan, which may remove the
  // original loop, if it becomes unreachable.
  MDNode *LID = OrigLoop->getLoopID();
  unsigned OrigLoopInvocationWeight = 0;
  std::optional<unsigned> OrigAverageTripCount =
      getLoopEstimatedTripCount(OrigLoop, &OrigLoopInvocationWeight);

  // A deferred byte lookup is widened only when the profiled exit usually
  // continues. A cheap scalar check handles the immediate exit even when
  // that profile is stale and leaves the original scalar short path intact.
  // Retaining the scalar loop preserves its exit edge, but its preheader
  // inputs will become resume values, so capture the original starts now.
  std::optional<FirstByteCheck> FirstCheck;
  if (EpilogueVecKind == EpilogueVectorizationKind::None && !HasRuntimeChecks &&
      !HasTailFolded && !Config.OptForSize && BestVF.isFixed() &&
      BestVF.isVector() && BestUF == 1 && hasDeferredByteTableLoads() &&
      BestVPlan.getScalarPreheader())
    FirstCheck = FirstByteCheck::get(*OrigLoop, *Legal, TTI);

  bool IsFourByteEpilogue =
      EpilogueVecKind == EpilogueVectorizationKind::Epilogue &&
      BestVF == ElementCount::getFixed(4);
  bool IsFullByteMainLoop =
      EpilogueVecKind != EpilogueVectorizationKind::Epilogue &&
      BestVF == FullByteCountVF;
  bool TryByteCountShuffle =
      (IsFourByteEpilogue || IsFullByteMainLoop) && BestUF == 1 &&
      !HasTailFolded && !Config.OptForSize &&
      matchByteCountTableLoad(*OrigLoop, *Legal, TTI, WiderByteCountVF);

  // The byte-count legality query can populate SCEV caches. Invalidate the
  // original loop after all preflight queries, just before changing its CFG.
  SE.forgetLoop(OrigLoop);
  SE.forgetBlockAndLoopDispositions();
  BestVPlan.execute(&State);

  if (FirstCheck) {
    if (BasicBlock *VectorPHBB = State.CFG.VPBB2IRBB.lookup(VectorPH))
      FirstCheck->insertOnVectorPath(*OrigLoop, *VectorPHBB, *LI, *DT, SE);
  }

  // 2.6. Maintain Loop Hints
  // Keep all loop hints from the original loop on the vector loop (we'll
  // replace the vectorizer-specific hints below).
  VPBasicBlock *HeaderVPBB = vputils::getFirstLoopHeader(BestVPlan, State.VPDT);
  // Add metadata to disable runtime unrolling a scalar loop when there
  // are no runtime checks about strides and memory. A scalar loop that is
  // rarely used is not worth unrolling.
  bool DisableRuntimeUnroll = !HasRuntimeChecks && !BestVF.isScalar();
  updateLoopMetadataAndProfileInfo(
      HeaderVPBB ? LI->getLoopFor(State.CFG.VPBB2IRBB.lookup(HeaderVPBB))
                 : nullptr,
      HeaderVPBB, BestVPlan,
      EpilogueVecKind == EpilogueVectorizationKind::Epilogue, LID,
      OrigAverageTripCount, OrigLoopInvocationWeight,
      estimateElementCount(EffectiveVF * BestUF, Config.getVScaleForTuning()),
      DisableRuntimeUnroll, UnrollVectorizedLoop);

  // 3. Remove redundant induction instructions, if a vector loop remains.
  BasicBlock *HeaderBB =
      HeaderVPBB ? State.CFG.VPBB2IRBB.lookup(HeaderVPBB) : nullptr;
  if (HeaderBB)
    legacyCSE(HeaderBB);

  // Wrap the generated blocks in VPIRBasicBlocks, so they can be used in the
  // epilogue plan.
  if (EpilogueVecKind == EpilogueVectorizationKind::MainLoop)
    for (VPBasicBlock *VPBB : to_vector(VPBlockUtils::blocksAs<VPBasicBlock>(
             vp_depth_first_shallow(BestVPlan.getEntry()))))
      if (!isa<VPIRBasicBlock>(VPBB)) {
        VPBasicBlock *IRVPBB = replaceVPBBWithIRVPBB(
            VPBB, State.CFG.VPBB2IRBB.at(VPBB), &BestVPlan);
        replace(TrackedBlocks, VPBB, IRVPBB);
      }

  // Nothing uses the recipe-to-value map after this point.
  if (TryByteCountShuffle && HeaderBB)
    lowerByteCountWithShuffle(*HeaderBB, BestVF.getFixedValue(), TTI,
                              Config.CostKind, SE);

  return ExpandedSCEVs;
}

bool VPRecipeBuilder::isPredicatedInst(Instruction *I) const {
  return CM.isPredicatedInst(I);
}

bool VPRecipeBuilder::prefersVectorizedAddressing() const {
  return CM.TTI.prefersVectorizedAddressing();
}

VPRecipeBase *VPRecipeBuilder::tryToWidenMemory(VPInstruction *VPI,
                                                VFRange &Range) {
  assert((VPI->getOpcode() == Instruction::Load ||
          VPI->getOpcode() == Instruction::Store) &&
         "Must be called with either a load or store");
  Instruction *I = VPI->getUnderlyingInstr();

  auto WillWiden = [&](ElementCount VF) -> bool {
    LoopVectorizationCostModel::InstWidening Decision =
        CM.getWideningDecision(I, VF);
    assert(Decision != LoopVectorizationCostModel::CM_Unknown &&
           "CM decision should be taken at this point.");
    if (Decision == LoopVectorizationCostModel::CM_Interleave)
      return true;
    if (CM.isScalarAfterVectorization(I, VF) ||
        CM.isProfitableToScalarize(I, VF))
      return false;
    return Decision != LoopVectorizationCostModel::CM_Scalarize;
  };

  if (!LoopVectorizationPlanner::getDecisionAndClampRange(WillWiden, Range))
    return nullptr;

  // If a mask is not required, drop it - use unmasked version for safe loads.
  // TODO: Determine if mask is needed in VPlan.
  VPValue *Mask = CM.isMaskRequired(I) ? VPI->getMask() : nullptr;

  // Determine if the pointer operand of the access is either consecutive or
  // reverse consecutive.
  LoopVectorizationCostModel::InstWidening Decision =
      CM.getWideningDecision(I, Range.Start);
  bool Reverse = Decision == LoopVectorizationCostModel::CM_Widen_Reverse;
  bool Consecutive =
      Reverse || Decision == LoopVectorizationCostModel::CM_Widen;

  VPValue *Ptr = VPI->getOpcode() == Instruction::Load ? VPI->getOperand(0)
                                                       : VPI->getOperand(1);
  Builder.setInsertPoint(VPI);
  if (Consecutive) {
    Ptr = Builder.createConsecutiveVectorPointer(
        Ptr, vputils::getLoadStoreValueType(VPI), Reverse, VPI->getDebugLoc());
  }

  if (Reverse && Mask)
    Mask = Builder.createNaryOp(VPInstruction::Reverse, Mask, I->getDebugLoc());

  if (VPI->getOpcode() == Instruction::Load) {
    auto *Load = cast<LoadInst>(I);
    auto *LoadR =
        Builder.createWidenLoad(*Load, Ptr, Mask, Consecutive, Load->getAlign(),
                                *VPI, Load->getDebugLoc());
    if (Reverse)
      return Builder.createNaryOp(VPInstruction::Reverse, LoadR,
                                  LoadR->getDebugLoc());
    return LoadR;
  }

  StoreInst *Store = cast<StoreInst>(I);
  VPValue *StoredVal = VPI->getOperand(0);
  if (Reverse)
    StoredVal = Builder.createNaryOp(VPInstruction::Reverse, StoredVal,
                                     Store->getDebugLoc());
  return Builder.createWidenStore(*Store, Ptr, StoredVal, Mask, Consecutive,
                                  Store->getAlign(), *VPI,
                                  Store->getDebugLoc());
}

bool VPRecipeBuilder::shouldWiden(Instruction *I, VFRange &Range) const {
  assert((!isa<UncondBrInst, CondBrInst, PHINode, LoadInst, StoreInst>(I)) &&
         "Instruction should have been handled earlier");
  // Instruction should be widened, unless it is scalar after vectorization,
  // scalarization is profitable or it is predicated.
  auto WillScalarize = [this, I](ElementCount VF) -> bool {
    return CM.isScalarAfterVectorization(I, VF) ||
           CM.isProfitableToScalarize(I, VF) ||
           CM.isScalarWithPredication(I, VF);
  };
  return !LoopVectorizationPlanner::getDecisionAndClampRange(WillScalarize,
                                                             Range);
}

VPRecipeWithIRFlags *VPRecipeBuilder::tryToWiden(VPInstruction *VPI) {
  auto *I = VPI->getUnderlyingInstr();
  switch (VPI->getOpcode()) {
  default:
    return nullptr;
  case Instruction::SDiv:
  case Instruction::UDiv:
  case Instruction::SRem:
  case Instruction::URem:
    // If not provably safe, use a masked intrinsic.
    if (CM.isPredicatedInst(I))
      return new VPWidenIntrinsicRecipe(
          getMaskedDivRemIntrinsic(VPI->getOpcode()), VPI->operands(),
          I->getType(), {}, {}, VPI->getDebugLoc());
    [[fallthrough]];
  case Instruction::Add:
  case Instruction::And:
  case Instruction::AShr:
  case Instruction::FAdd:
  case Instruction::FCmp:
  case Instruction::FDiv:
  case Instruction::FMul:
  case Instruction::FNeg:
  case Instruction::FRem:
  case Instruction::FSub:
  case Instruction::ICmp:
  case Instruction::LShr:
  case Instruction::Mul:
  case Instruction::Or:
  case Instruction::Select:
  case Instruction::Shl:
  case Instruction::Sub:
  case Instruction::Xor:
  case Instruction::Freeze:
  case Instruction::ExtractValue:
    return new VPWidenRecipe(*I, VPI->operandsWithoutMask(), *VPI, *VPI,
                             VPI->getDebugLoc());
  };
}

VPHistogramRecipe *VPRecipeBuilder::widenIfHistogram(VPInstruction *VPI) {
  if (VPI->getOpcode() != Instruction::Store)
    return nullptr;

  const HistogramInfo *HistInfo =
      Legal->getHistogramInfo(cast<StoreInst>(VPI->getUnderlyingInstr()));
  if (!HistInfo)
    return nullptr;

  SmallVector<VPValue *, 3> HGramOps;
  // Bucket address.
  HGramOps.push_back(VPI->getOperand(1));
  // Increment value.
  HGramOps.push_back(Plan.getOrAddLiveIn(HistInfo->Update->getOperand(1)));

  // In case of predicated execution (due to tail-folding, or conditional
  // execution, or both), pass the relevant mask.
  if (VPValue *Mask = VPI->getMask())
    HGramOps.push_back(Mask);

  return new VPHistogramRecipe(HistInfo->UpdateKind, HGramOps,
                               cast<VPIRMetadata>(*VPI), VPI->getDebugLoc());
}

std::optional<CompressedPtrInfo>
VPRecipeBuilder::getCompressedPtrInfo(VPInstruction *VPI) {
  if (!is_contained({Instruction::Load, Instruction::Store}, VPI->getOpcode()))
    return std::nullopt;
  Instruction *I = VPI->getUnderlyingInstr();
  return Legal->getCompressedPtrInfo(getLoadStorePointerOperand(I));
}

VPWidenMemIntrinsicRecipe *
VPRecipeBuilder::widenCompressedLoadOrStore(VPInstruction *VPI) {
  assert(getCompressedPtrInfo(VPI) && "Expected a compressed load/store");

  VPBuilder::InsertPointGuard Guard(Builder);
  Builder.setInsertPoint(VPI);

  VPValue *Mask = VPI->getMask();
  Type *AccessTy = vputils::getLoadStoreValueType(VPI);
  Align Alignment = getLoadStoreAlignment(VPI->getUnderlyingInstr());

  VPValue *Ptr = VPI->getOpcode() == Instruction::Load ? VPI->getOperand(0)
                                                       : VPI->getOperand(1);
  Ptr = Builder.createConsecutiveVectorPointer(Ptr, AccessTy,
                                               /*Reverse=*/false,
                                               VPI->getDebugLoc());

  // Note: For expandload we fill masked-off lanes with passthru poison.
  if (VPI->getOpcode() == Instruction::Load)
    return new VPWidenMemIntrinsicRecipe(
        Intrinsic::masked_expandload, {Ptr, Mask, Plan.getPoison(AccessTy)},
        AccessTy, Alignment, *VPI, VPI->getDebugLoc());

  VPValue *StoredValue = VPI->getOperand(0);
  return new VPWidenMemIntrinsicRecipe(Intrinsic::masked_compressstore,
                                       {StoredValue, Ptr, Mask}, AccessTy,
                                       Alignment, *VPI, VPI->getDebugLoc());
}

bool VPRecipeBuilder::replaceWithFinalIfReductionStore(
    VPInstruction *VPI, VPBuilder &FinalRedStoresBuilder) {
  StoreInst *SI;
  if ((SI = dyn_cast<StoreInst>(VPI->getUnderlyingInstr())) &&
      Legal->isInvariantAddressOfReduction(SI->getPointerOperand())) {
    // Only create recipe for the final invariant store of the reduction.
    if (Legal->isInvariantStoreOfReduction(SI)) {
      VPValue *Val = VPI->getOperand(0);
      VPValue *Addr = VPI->getOperand(1);
      // We need to store the exiting value of the reduction, so use the blend
      // if tail folded.
      if (auto *Blend = VPlanPatternMatch::findSingleUser<VPBlendRecipe>(Val))
        Val = Blend;
      [[maybe_unused]] auto *Rdx =
          VPlanPatternMatch::findSingleUser<VPReductionPHIRecipe>(Val);
      assert((isa<VPIRValue>(Val) || !Rdx || Rdx->getBackedgeValue() == Val) &&
             "Store of reduction thats not the backedge value?");
      auto *Recipe = new VPReplicateRecipe(
          SI, {Val, Addr}, true /* IsUniform */, nullptr /*Mask*/, *VPI, *VPI,
          VPI->getDebugLoc());
      FinalRedStoresBuilder.insert(Recipe);
    }
    VPI->eraseFromParent();
    return true;
  }

  return false;
}

VPSingleDefRecipe *VPRecipeBuilder::handleReplication(VPInstruction *VPI,
                                                      VFRange &Range) {
  auto *I = VPI->getUnderlyingInstr();
  bool IsUniform = LoopVectorizationPlanner::getDecisionAndClampRange(
      [&](ElementCount VF) { return CM.isUniformAfterVectorization(I, VF); },
      Range);

  bool IsPredicated = CM.isPredicatedInst(I);

  // Even if the instruction is not marked as uniform, there are certain
  // intrinsic calls that can be effectively treated as such, so we check for
  // them here. Conservatively, we only do this for scalable vectors, since
  // for fixed-width VFs we can always fall back on full scalarization.
  if (!IsUniform && Range.Start.isScalable() && isa<IntrinsicInst>(I)) {
    switch (cast<IntrinsicInst>(I)->getIntrinsicID()) {
    case Intrinsic::assume:
    case Intrinsic::lifetime_start:
    case Intrinsic::lifetime_end:
      // For scalable vectors if one of the operands is variant then we still
      // want to mark as uniform, which will generate one instruction for just
      // the first lane of the vector. We can't scalarize the call in the same
      // way as for fixed-width vectors because we don't know how many lanes
      // there are.
      //
      // The reasons for doing it this way for scalable vectors are:
      //   1. For the assume intrinsic generating the instruction for the first
      //      lane is still be better than not generating any at all. For
      //      example, the input may be a splat across all lanes.
      //   2. For the lifetime start/end intrinsics the pointer operand only
      //      does anything useful when the input comes from a stack object,
      //      which suggests it should always be uniform. For non-stack objects
      //      the effect is to poison the object, which still allows us to
      //      remove the call.
      IsUniform = true;
      break;
    default:
      break;
    }
  }
  VPValue *BlockInMask = nullptr;
  if (!IsPredicated) {
    // Finalize the recipe for Instr, first if it is not predicated.
    LLVM_DEBUG(dbgs() << "LV: Scalarizing:" << *I << "\n");
  } else {
    LLVM_DEBUG(dbgs() << "LV: Scalarizing and predicating:" << *I << "\n");
    // Instructions marked for predication are replicated and a mask operand is
    // added initially. Masked replicate recipes will later be placed under an
    // if-then construct to prevent side-effects. Generate recipes to compute
    // the block mask for this region.
    BlockInMask = VPI->getMask();
  }

  // Note that there is some custom logic to mark some intrinsics as uniform
  // manually above for scalable vectors, which this assert needs to account for
  // as well.
  assert((Range.Start.isScalar() || !IsUniform || !IsPredicated ||
          (Range.Start.isScalable() && isa<IntrinsicInst>(I))) &&
         "Should not predicate a uniform recipe");
  if (IsUniform) {
    return VPBuilder::createSingleScalarOp(
        VPI->getOpcode(), VPI->operandsWithoutMask(), BlockInMask, *VPI, *VPI,
        VPI->getDebugLoc(), VPI->getScalarType(), I);
  }
  auto *Recipe = new VPReplicateRecipe(I, VPI->operandsWithoutMask(),
                                       /*IsSingleScalar=*/false, BlockInMask,
                                       *VPI, *VPI, VPI->getDebugLoc());
  return Recipe;
}

VPRecipeBase *
VPRecipeBuilder::tryToCreateWidenNonPhiRecipe(VPSingleDefRecipe *R,
                                              VFRange &Range) {
  assert(!R->isPhi() && "phis must be handled earlier");
  auto *VPI = cast<VPInstruction>(R);
  assert(VPI->getOpcode() != Instruction::Call &&
         "Call should have been handled by makeCallWideningDecisions");

  // All widen recipes below deal only with VF > 1.
  if (LoopVectorizationPlanner::getDecisionAndClampRange(
          [&](ElementCount VF) { return VF.isScalar(); }, Range))
    return nullptr;

  Instruction *Instr = R->getUnderlyingInstr();
  assert(!is_contained({Instruction::Load, Instruction::Store},
                       VPI->getOpcode()) &&
         "Should have been handled prior to this!");

  // An extractvalue takes the shape of its operand: we cannot extract a lane
  // from a widened struct, nor build a struct from replicated lanes.
  if (VPI->getOpcode() == Instruction::ExtractValue) {
    bool IsSingleScalar = vputils::isSingleScalar(VPI);
    if (IsSingleScalar || vputils::doesGeneratePerAllLanes(VPI))
      return new VPReplicateRecipe(
          Instr, VPI->operandsWithoutMask(), IsSingleScalar,
          /*Mask=*/nullptr, *VPI, *VPI, VPI->getDebugLoc());
    return tryToWiden(VPI);
  }

  if (!shouldWiden(Instr, Range))
    return nullptr;

  if (VPI->getOpcode() == Instruction::GetElementPtr) {
    auto *GEP = cast<GetElementPtrInst>(Instr);
    return new VPWidenGEPRecipe(GEP->getSourceElementType(),
                                VPI->operandsWithoutMask(), *VPI,
                                VPI->getDebugLoc(), GEP);
  }

  if (Instruction::isCast(VPI->getOpcode())) {
    auto *CI = cast<CastInst>(Instr);
    return new VPWidenCastRecipe(CI->getOpcode(), VPI->getOperand(0),
                                 VPI->getScalarType(), CI, *VPI, *VPI,
                                 VPI->getDebugLoc());
  }

  return tryToWiden(VPI);
}

// To allow RUN_VPLAN_PASS to print the VPlan after VF/UF independent
// optimizations.
static void printOptimizedVPlan(VPlan &) {}

#ifndef NDEBUG
/// Cross-check the execution frequencies recorded in \p Plan against
/// BlockFrequencyInfo for the blocks of \p OrigLoop.
/// FIXME: Temporary verification aid, to be removed.
static bool verifyExecutionFrequenciesMatchBFI(VPlan &Plan, Loop *OrigLoop,
                                               LoopInfo *LI,
                                               LoopVectorizationCostModel &CM) {
  // Limited to loops with the latch as only exiting block
  if (OrigLoop->getExitingBlock() != OrigLoop->getLoopLatch())
    return true;

  // Visit the loop body in the same order as recordExecutionFrequencies. Both
  // are reverse post-orders of the same CFG, so indices correspond.
  VPBasicBlock *Header = VPBlockUtils::getPlainCFGHeaderAndLatch(Plan).first;
  SmallVector<VPBasicBlock *> Blocks = vp_rpo_plain_cfg_loop_body(Header);
  assert(Blocks.size() == OrigLoop->getNumBlocks() &&
         "loop body and original loop must have the same blocks");

  LoopBlocksRPO OrigRPO(OrigLoop);
  OrigRPO.perform(LI);

  // Only request the expensive BFI once the cheap bail-outs are past.
  BlockFrequencyInfo &BFI = CM.getBFI();
  uint64_t HeaderFreq = BFI.getBlockFreq(OrigLoop->getHeader()).getFrequency();
  if (HeaderFreq == 0)
    return true;

  // BFI's fixed-point mass propagation loses up to 1 ULP per edge, so bound the
  // error by the number of edges in the region.
  uint64_t Edges = 0;
  for (const VPBasicBlock *VPBB : Blocks)
    Edges += VPBB->getNumSuccessors();
  uint64_t Tolerance = Edges + BranchProbability::getDenominator() / HeaderFreq;

  for (const auto &[VPBB, BB] :
       zip_equal(drop_begin(Blocks), drop_begin(OrigRPO))) {
    // Nothing to check for blocks without a recorded frequency.
    std::optional<VPExecutionFrequency> Freq =
        getRecordedExecutionFrequency(VPBB);
    if (!Freq)
      continue;
    BranchProbability Computed = vputils::getExecutionProbability(Freq->Freq);

    // Clamp to the header's frequency, which BFI's rounding may exceed.
    uint64_t BBFreq = BFI.getBlockFreq(BB).getFrequency();
    BranchProbability Expected = BranchProbability::getBranchProbability(
        std::min(BBFreq, HeaderFreq), HeaderFreq);
    if (AbsoluteDifference(Computed.getNumerator(), Expected.getNumerator()) <=
        Tolerance)
      continue;

    errs() << "Block frequency mismatch for " << VPBB->getName() << ": VPlan "
           << Computed << ", BlockFrequencyInfo " << Expected << "\n";
    return false;
  }
  return true;
}
#endif

VPlanPtr LoopVectorizationPlanner::tryToBuildVPlan1() {
  DeferredByteTableLoads.clear();
  bool IsInnerLoop = OrigLoop->isInnermost();

  // Set up loop versioning for inner loops with memory runtime checks.
  // Outer loops don't have LoopAccessInfo since canVectorizeMemory() is not
  // called for them.
  std::optional<LoopVersioning> LVer;
  if (IsInnerLoop) {
    const LoopAccessInfo *LAI = Legal->getLAI();
    LVer.emplace(*LAI, LAI->getRuntimePointerChecking()->getChecks(), OrigLoop,
                 LI, DT, PSE.getSE());
    if (!LAI->getRuntimePointerChecking()->getChecks().empty() &&
        !LAI->getRuntimePointerChecking()->getDiffChecks()) {
      // Only use noalias metadata when using memory checks guaranteeing no
      // overlap across all iterations.
      LVer->prepareNoAliasMetadata();
    }
  }

  // Create initial base VPlan0, to serve as common starting point for all
  // candidates built later for specific VF ranges.
  auto VPlan0 = VPlanTransforms::buildVPlan0(
      OrigLoop, *LI, Legal->getWidestInductionType(), PSE,
      Legal->getBackedgeTakenCount(), LVer ? &*LVer : nullptr, GetBPI);

  VPDominatorTree VPDT(*VPlan0);
  if (const LoopAccessInfo *LAI = Legal->getLAI())
    RUN_VPLAN_PASS(VPlanTransforms::replaceSymbolicStrides, *VPlan0, PSE,
                   LAI->getSymbolicStrides(), VPDT);
  RUN_VPLAN_PASS(VPlanTransforms::combineRecipes, *VPlan0);
  RUN_VPLAN_PASS(VPlanTransforms::removeDeadRecipes, *VPlan0);
  if (IsInnerLoop) {
    RUN_VPLAN_PASS(VPlanTransforms::recordExecutionFrequencies, *VPlan0);
    assert(verifyExecutionFrequenciesMatchBFI(*VPlan0, OrigLoop, LI, *CM) &&
           "execution frequencies do not match the loop's block frequencies");
  }

  // Create recipes for header phis. For outer loops, reductions, recurrences
  // and in-loop reductions are empty since legality doesn't detect them.
  if (!RUN_VPLAN_PASS(
          VPlanTransforms::createHeaderPhiRecipes, *VPlan0, PSE, *OrigLoop, ORE,
          VPDT, Legal->getInductionVars(), Legal->getReductionVars(),
          Legal->getConditionalInductions(), Legal->getFixedOrderRecurrences(),
          Config.getInLoopReductions(), Config.getHints().allowReordering())) {
    return nullptr;
  }

  if (const LoopAccessInfo *LAI = Legal->getLAI())
    RUN_VPLAN_PASS(VPlanTransforms::replaceSymbolicStrides, *VPlan0, PSE,
                   LAI->getSymbolicStrides(), VPDT);

  // Without -vplan-outer-loop-legality-checks, trust the explicit vectorization
  // pragma that vectorizing the outer loop is safe.
  if (!IsInnerLoop && Opts.vplan_outer_loop_legality_checks &&
      !proveOuterLoopMemorySafety(*VPlan0, PSE, *Legal->getAA(), VPDT,
                                  OrigLoop)) {
    reportVectorizationFailure(
        "Cannot prove outer loop memory accesses safe",
        "cannot prove memory accesses in outer loop are safe to vectorize",
        "CantProveOuterLoopMemSafety", ORE, OrigLoop);
    return nullptr;
  }

  // Add surviving induction predicates to PSE and check constraints.
  bool ForceVectorization =
      Config.getHints().getForce() == LoopVectorizeHints::FK_Enabled;
  bool OptForSize = !ForceVectorization &&
                    CM->EpilogueLoweringStatus == CM_EpilogueNotAllowedOptSize;
  unsigned SCEVCheckThreshold = ForceVectorization
                                    ? Opts.pragma_vectorize_scev_check_threshold
                                    : Opts.vectorize_scev_check_threshold;
  if (!RUN_VPLAN_PASS(VPlanTransforms::finalizeSCEVPredicates, *VPlan0, PSE,
                      OptForSize, SCEVCheckThreshold, ORE, OrigLoop))
    return nullptr;

  // If we're vectorizing a loop with an uncountable exit, make sure that the
  // recipes are safe to handle.
  // TODO: Remove this once we can properly check the VPlan itself for the
  //       presence of an uncountable exit.
  if (Legal->hasUncountableEarlyExit()) {
    if (!RUN_VPLAN_PASS(VPlanTransforms::splitCombinedExits, *VPlan0, PSE,
                        OrigLoop))
      return nullptr;

    if (!RUN_VPLAN_PASS(VPlanTransforms::handleUncountableExits, *VPlan0, ORE,
                        OrigLoop, PSE, *DT, Legal->getAssumptionCache(), Config,
                        &DeferredByteTableLoads)) {
      return nullptr;
    }
  } else {
    RUN_VPLAN_PASS(VPlanTransforms::handleCountableEarlyExits, *VPlan0);
  }

  RUN_VPLAN_PASS(VPlanTransforms::createLoopRegions, *VPlan0,
                 getDebugLocFromInstOrOperands(Legal->getPrimaryInduction()));
  if (CM->foldTailByMasking())
    RUN_VPLAN_PASS(VPlanTransforms::foldTailByMasking, *VPlan0);
  RUN_VPLAN_PASS(VPlanTransforms::addMiddleCheck, *VPlan0);

  RUN_VPLAN_PASS(VPlanTransforms::introduceMasksAndLinearize, *VPlan0);

  return VPlan0;
}

void LoopVectorizationPlanner::buildVPlans(VPlan &VPlan1, ElementCount MinVF,
                                           ElementCount MaxVF) {
  if (ElementCount::isKnownGT(MinVF, MaxVF))
    return;

  auto MaxVFTimes2 = MaxVF * 2;
  for (ElementCount VF = MinVF; ElementCount::isKnownLT(VF, MaxVFTimes2);) {
    VFRange SubRange = {VF, MaxVFTimes2};
    auto Plan =
        tryToBuildVPlan(std::unique_ptr<VPlan>(VPlan1.duplicate()), SubRange);
    VF = SubRange.End;

    if (!Plan)
      continue;

    // Now optimize the initial VPlan.
    RUN_VPLAN_PASS(VPlanTransforms::hoistPredicatedLoads, *Plan, PSE, OrigLoop);
    RUN_VPLAN_PASS(VPlanTransforms::sinkPredicatedStores, *Plan, PSE, OrigLoop);
    RUN_VPLAN_PASS(VPlanTransforms::truncateToMinimalBitwidths, *Plan,
                   Config.getMinimalBitwidths());
    RUN_VPLAN_PASS(VPlanTransforms::optimize, *Plan);
    // TODO: try to put addExplicitVectorLength close to addActiveLaneMask
    if (CM->foldTailWithEVL()) {
      RUN_VPLAN_PASS(VPlanTransforms::addExplicitVectorLength, *Plan,
                     Config.getMaxSafeElements());
      RUN_VPLAN_PASS(VPlanTransforms::optimizeEVLMasks, *Plan);
      VPCostContext CostCtx(*TLI, *Plan, *CM, Config);
      RUN_VPLAN_PASS(VPlanTransforms::foldPredicateMerge, *Plan, CostCtx);
    }

    if (auto P =
            RUN_VPLAN_PASS(VPlanTransforms::narrowInterleaveGroups, *Plan, TTI))
      VPlans.push_back(std::move(P));

    TailFoldingStyle Style = CM->getTailFoldingStyle();
    RUN_VPLAN_PASS(VPlanTransforms::materializeHeaderMaskAndLastActiveLane,
                   *Plan, useActiveLaneMask(Style),
                   useActiveLaneMaskForControlFlow(Style));

    RUN_VPLAN_PASS_NO_VERIFY(printOptimizedVPlan, *Plan);
    assert(verifyVPlanIsValid(*Plan) && "VPlan is invalid");
    VPlans.push_back(std::move(Plan));
  }
}

namespace {
struct ByteClassification {
  static constexpr unsigned NumBytes = 256;
  static constexpr unsigned MaxRanges = 3;

  struct Range {
    unsigned Begin;
    unsigned End; // Exclusive.
    unsigned IgnoredBit = 0;
  };

  std::array<unsigned, 2> Outputs;
  std::array<SmallVector<Range, MaxRanges>, 2> Ranges;
  bool Toggle;
  bool FoldedPredicate;

  static std::optional<ByteClassification>
  get(Constant *Initializer, Type *ByteTy, unsigned IndexBits,
      const DataLayout &DL, unsigned Mask, std::optional<bool> FoldEqualZero,
      std::optional<unsigned> AdditionalMember);

private:
  static std::optional<ByteClassification>
  classifyRanges(ArrayRef<unsigned> Values, bool Toggle, bool FoldedPredicate);
};

struct ByteTableAddress {
  GlobalVariable *Table;
  Value *Index;
  unsigned IndexBits;
};

struct ByteTableLookup {
  LoadInst *Load;
  GetElementPtrInst *GEP;
  ByteTableAddress Address;
  VPValue *Byte;
};
} // namespace

std::optional<ByteClassification>
ByteClassification::get(Constant *Initializer, Type *ByteTy, unsigned IndexBits,
                        const DataLayout &DL, unsigned Mask,
                        std::optional<bool> FoldEqualZero,
                        std::optional<unsigned> AdditionalMember) {
  // Recognize two constant outputs or a map that toggles fixed input bits
  // for one byte class. The latter also handles identity-or-case mappings.
  std::array<unsigned, NumBytes> Values;
  SmallVector<unsigned, 3> Outputs, Toggles;
  for (unsigned I = 0; I != NumBytes; ++I) {
    auto *C = dyn_cast_or_null<ConstantInt>(ConstantFoldLoadFromConst(
        Initializer, ByteTy, APInt(IndexBits, I), DL));
    if (!C)
      return std::nullopt;
    Values[I] = C->getZExtValue() & Mask;
    if (Outputs.size() <= 2 && !is_contained(Outputs, Values[I]))
      Outputs.push_back(Values[I]);
    if (Toggles.size() <= 2 && !is_contained(Toggles, Values[I] ^ I))
      Toggles.push_back(Values[I] ^ I);
    if (!FoldEqualZero && Outputs.size() > 2 && Toggles.size() > 2)
      return std::nullopt;
  }

  bool Toggle = Outputs.size() > 2;
  if (!Toggle || (Toggles.size() <= 2 && is_contained(Toggles, 0u)))
    if (auto Classification = classifyRanges(Values, Toggle, false))
      return Classification;

  // A zero test may still have a concise binary classification even when
  // the masked table values themselves have too many distinct outputs or
  // ranges. Reuse the decoded bytes and include any folded exception.
  if (!FoldEqualZero)
    return std::nullopt;
  for (unsigned I = 0; I != NumBytes; ++I)
    Values[I] = ((Values[I] == 0) == *FoldEqualZero) || AdditionalMember == I;
  return classifyRanges(Values, false, true);
}

std::optional<ByteClassification>
ByteClassification::classifyRanges(ArrayRef<unsigned> Values, bool Toggle,
                                   bool FoldedPredicate) {
  ByteClassification Result;
  Result.Toggle = Toggle;
  Result.FoldedPredicate = FoldedPredicate;
  auto ClassValue = [&](unsigned I) { return Values[I] ^ (Toggle ? I : 0); };

  // Build both polarities. A complement can be cheaper, particularly when
  // valid bytes make up most of the domain.
  Result.Outputs = {ClassValue(0), ClassValue(0)};
  for (unsigned Begin = 0; Begin != NumBytes;) {
    unsigned End = Begin + 1;
    unsigned Value = ClassValue(Begin);
    while (End != NumBytes && ClassValue(End) == Value)
      ++End;
    unsigned Class = Value != Result.Outputs[0];
    Result.Outputs[Class] = Value;
    Result.Ranges[Class].push_back({Begin, End});
    Begin = End;
    if (Result.Ranges[0].size() > MaxRanges &&
        Result.Ranges[1].size() > MaxRanges)
      return std::nullopt;
  }
  return Result;
}

static std::optional<ByteTableAddress>
matchByteTableAddress(LoadInst *Load, GetElementPtrInst *GEP) {
  if (!Load->isSimple() || !Load->getType()->isIntegerTy(8))
    return std::nullopt;

  auto *Table = dyn_cast<GlobalVariable>(GEP->getPointerOperand());
  if (!Table || !Table->isConstant() || !Table->hasDefinitiveInitializer())
    return std::nullopt;

  const DataLayout &DL = Load->getDataLayout();
  unsigned IndexBits = DL.getIndexTypeSizeInBits(GEP->getType());
  if (IndexBits <= 8 || !Table->getValueType()->isSized() ||
      DL.getTypeAllocSize(Table->getValueType()).getKnownMinValue() <
          ByteClassification::NumBytes)
    return std::nullopt;

  // Support both array GEPs and byte offsets into packed constants. In
  // either case the only variable offset must be the unsigned byte index.
  APInt Offset(IndexBits, 0);
  SmallMapVector<Value *, APInt, 4> VariableOffsets;
  if (!GEP->collectOffset(DL, IndexBits, VariableOffsets, Offset) ||
      !Offset.isZero() || VariableOffsets.size() != 1 ||
      !VariableOffsets.front().second.isOne())
    return std::nullopt;
  return ByteTableAddress{Table, VariableOffsets.front().first, IndexBits};
}

static const LoadInst *
matchByteCountTableLoad(const Loop &L, const LoopVectorizationLegality &Legal,
                        const TargetTransformInfo &TTI, ElementCount VF) {
  using namespace llvm::PatternMatch;
  const auto &Reductions = Legal.getReductionVars();
  if (L.getNumBlocks() != 1 || Reductions.size() != 1)
    return nullptr;

  auto *Phi = Reductions.begin()->first;
  const RecurrenceDescriptor &Reduction = Reductions.begin()->second;
  if (!Phi->getType()->isIntegerTy(64) ||
      !TTI.isLegalToVectorizeReduction(Reduction, VF) ||
      TTI.getNumberOfParts(VectorType::get(Phi->getType(), VF)) != 2)
    return nullptr;

  Value *Condition;
  if (!match(Reduction.getLoopExitInstr(),
             m_c_Add(m_Specific(Phi), m_ZExt(m_Value(Condition)))) ||
      !Condition->getType()->isIntegerTy(1))
    return nullptr;

  auto *Test = dyn_cast<ICmpInst>(Condition);
  if (!Test || !Test->isEquality())
    return nullptr;
  Value *Flags = Test->getOperand(0);
  Value *Zero = Test->getOperand(1);
  if (match(Flags, m_ZeroInt()))
    std::swap(Flags, Zero);
  if (!match(Zero, m_ZeroInt()))
    return nullptr;
  Value *MaskedFlags;
  if (match(Flags, m_c_And(m_Value(MaskedFlags), m_ConstantInt())))
    Flags = MaskedFlags;

  auto *TableLoad = dyn_cast<LoadInst>(Flags);
  if (!TableLoad)
    return nullptr;
  auto *GEP = dyn_cast<GetElementPtrInst>(TableLoad->getPointerOperand());
  if (!GEP)
    return nullptr;
  auto Address = matchByteTableAddress(TableLoad, GEP);
  if (!Address || !isa<ZExtInst>(Address->Index))
    return nullptr;
  Value *Byte = Address->Index;
  while (auto *Ext = dyn_cast<ZExtInst>(Byte))
    Byte = Ext->getOperand(0);
  auto *Input = dyn_cast<LoadInst>(Byte);
  if (!Input || !L.contains(Input) || !Input->isSimple() ||
      !Input->getType()->isIntegerTy(8) ||
      Legal.isConsecutivePtr(Input->getType(), Input->getPointerOperand()) !=
          1 ||
      TTI.getNumberOfParts(VectorType::get(Input->getType(), VF)) != 1)
    return nullptr;

  for (const Instruction &I : *L.getHeader())
    if (&I != Input && &I != TableLoad && I.mayReadOrWriteMemory())
      return nullptr;
  return TableLoad;
}

// Use the ratio of continuation to early exits as a run-length estimate.
static uint64_t getProfiledByteScanRunLength(const CondBrInst *Br,
                                             const Loop &L) {
  if (!Br || !L.contains(Br->getParent()))
    return 0;
  bool TrueContinues = L.contains(Br->getSuccessor(0));
  if (TrueContinues == L.contains(Br->getSuccessor(1)))
    return 0;
  uint64_t TrueWeight, FalseWeight;
  if (!extractBranchWeights(*Br, TrueWeight, FalseWeight))
    return 0;
  uint64_t ContinueWeight = TrueContinues ? TrueWeight : FalseWeight;
  uint64_t ExitWeight = TrueContinues ? FalseWeight : TrueWeight;
  if (!ContinueWeight)
    return 0;
  return ExitWeight ? divideCeil(ContinueWeight, ExitWeight)
                    : std::numeric_limits<uint64_t>::max();
}

bool llvm::isEarlyExitByteClassificationTableLoad(LoadInst &Load,
                                                  const Loop &L) {
  if (Load.getFunction()->hasOptSize() || mustSuppressSpeculation(Load) ||
      getProfiledByteScanRunLength(
          dyn_cast<CondBrInst>(Load.getParent()->getTerminator()), L) <= 1)
    return false;
  auto *GEP = dyn_cast<GetElementPtrInst>(Load.getPointerOperand());
  if (!GEP)
    return false;
  auto Address = matchByteTableAddress(&Load, GEP);
  if (!Address || !isa<ZExtInst>(Address->Index))
    return false;
  Value *Byte = Address->Index;
  while (auto *Ext = dyn_cast<ZExtInst>(Byte))
    Byte = Ext->getOperand(0);
  return Byte->getType()->isIntegerTy(8);
}

static std::optional<ByteTableLookup>
matchByteTableLookup(VPInstruction &TableLoad) {
  auto *Load = dyn_cast_or_null<LoadInst>(TableLoad.getUnderlyingValue());
  if (!Load || TableLoad.getNumUsers() == 0)
    return std::nullopt;

  auto *Ptr = dyn_cast<VPInstruction>(TableLoad.getOperand(0));
  if (!Ptr || Ptr->getOpcode() != Instruction::GetElementPtr)
    return std::nullopt;
  auto *GEP = dyn_cast_or_null<GetElementPtrInst>(Ptr->getUnderlyingValue());
  if (!GEP)
    return std::nullopt;
  auto Address = matchByteTableAddress(Load, GEP);
  if (!Address)
    return std::nullopt;
  auto *VPTable = dyn_cast<VPIRValue>(Ptr->getOperand(0));
  if (!VPTable || VPTable->getValue() != Address->Table)
    return std::nullopt;

  VPValue *Byte = nullptr;
  for (unsigned I = 1; I < Ptr->getNumOperandsWithoutMask(); ++I) {
    VPValue *V = Ptr->getOperand(I);
    if (V->getUnderlyingValue() != Address->Index ||
        V->getScalarType()->getIntegerBitWidth() <= 8)
      continue;
    while (auto *Ext = dyn_cast<VPInstruction>(V)) {
      if (Ext->getOpcode() != Instruction::ZExt)
        break;
      V = Ext->getOperand(0);
    }
    if (V->getScalarType()->isIntegerTy(8))
      Byte = V;
  }
  if (!Byte)
    return std::nullopt;
  return ByteTableLookup{Load, GEP, *Address, Byte};
}

// Follow the classification to the scalar branch whose profile will be
// used for the vector candidate.
static uint64_t getProfiledByteScanRunLength(const VPInstruction &Root,
                                             const Loop &L) {
  const Value *Condition = Root.getUnderlyingValue();
  if (!Condition)
    return 0;
  if (!Condition->getType()->isIntegerTy(1)) {
    const Use *U = Condition->getSingleUndroppableUse();
    const auto *Test = U ? dyn_cast<ICmpInst>(U->getUser()) : nullptr;
    if (!Test || !Test->isEquality() ||
        !isa<ConstantInt>(Test->getOperand(1 - U->getOperandNo())))
      return 0;
    Condition = Test;
  }

  const Use *U = Condition->getSingleUndroppableUse();
  const auto *Br = U ? dyn_cast<CondBrInst>(U->getUser()) : nullptr;
  return Br && Br->getCondition() == Condition
             ? getProfiledByteScanRunLength(Br, L)
             : 0;
}

// A byte lookup can be much more expensive to vectorize than to scalarize.
// Replace small byte classes with comparisons in the vector plan. The scalar
// fallback and remainder keep the original table lookup.
static void lowerByteClassificationTables(
    VPlan &Plan, VFRange &Range, const TargetTransformInfo &TTI,
    TTI::TargetCostKind CostKind, const Loop &L,
    std::optional<unsigned> VScaleForTuning,
    const SmallPtrSetImpl<const LoadInst *> &DeferredByteTableLoads,
    SmallPtrSetImpl<const LoadInst *> &LoweredByteTableLoads,
    const LoadInst *WiderCountLoad) {
  if (Range.Start.isScalar())
    return;

  using namespace llvm::VPlanPatternMatch;
  constexpr unsigned NumBytes = ByteClassification::NumBytes;
  constexpr unsigned MaxRanges = ByteClassification::MaxRanges;

  bool Changed = false;
  for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
           vp_depth_first_shallow(Plan.getVectorLoopRegion()->getEntry()))) {
    for (VPInstruction &TableLoad : make_isa_range<VPInstruction>(*VPBB)) {
      auto Lookup = matchByteTableLookup(TableLoad);
      if (!Lookup)
        continue;
      auto *Load = Lookup->Load;
      bool IsDeferred = DeferredByteTableLoads.contains(Load);
      VPValue *Byte = Lookup->Byte;

      // A table can hold several flags. Classify the masked values when only
      // one flag (or a fixed group of flags) is used.
      VPInstruction *Root = &TableLoad;
      uint64_t Mask = 255;
      if (auto *And =
              dyn_cast_or_null<VPInstruction>(TableLoad.getSingleUser()))
        if (const APInt *C;
            match(And, m_c_Binary<Instruction::And>(m_Specific(&TableLoad),
                                                    m_APInt(C)))) {
          Root = And;
          Mask = C->getZExtValue();
        }

      VPInstruction *Predicate = nullptr;
      std::optional<bool> FoldEqualZero;
      if (auto *Test = dyn_cast_or_null<VPInstruction>(Root->getSingleUser())) {
        CmpPredicate Pred;
        auto *TestValue = static_cast<VPValue *>(Test);
        if ((match(TestValue, m_ICmp(Pred, m_Specific(Root), m_ZeroInt())) ||
             match(TestValue, m_ICmp(Pred, m_ZeroInt(), m_Specific(Root)))) &&
            (Pred == ICmpInst::ICMP_EQ || Pred == ICmpInst::ICMP_NE)) {
          Predicate = Test;
          FoldEqualZero = Pred == ICmpInst::ICMP_EQ;
        }
      }

      std::optional<unsigned> AdditionalMember;
      if (IsDeferred && FoldEqualZero && !*FoldEqualZero) {
        // An exception can bring the profiled predicate within the range
        // limit. Only consume the disjunction when it is the only user of
        // the comparison.
        auto *Union =
            dyn_cast_or_null<VPInstruction>(Predicate->getSingleUser());
        const APInt *Exception;
        if (Union &&
            match(Union, m_c_Binary<Instruction::Or>(
                             m_Specific(Predicate),
                             m_SpecificICmp(ICmpInst::ICMP_EQ, m_Specific(Byte),
                                            m_APInt(Exception))))) {
          Predicate = Union;
          AdditionalMember = Exception->getZExtValue();
        }
      }

      Type *ByteTy = Load->getType();
      auto Classification = ByteClassification::get(
          Lookup->Address.Table->getInitializer(), ByteTy,
          Lookup->Address.IndexBits, Load->getDataLayout(), Mask, FoldEqualZero,
          AdditionalMember);
      if (!Classification)
        continue;
      if (Classification->FoldedPredicate)
        Root = Predicate;
      uint64_t ProfiledRunLength =
          IsDeferred ? getProfiledByteScanRunLength(*Root, L) : 0;
      if (IsDeferred && ProfiledRunLength <= 1)
        continue;
      bool IsPredicate = Root->getScalarType()->isIntegerTy(1);
      const auto &Result = Classification->Outputs;
      const auto &Ranges = Classification->Ranges;
      bool Toggle = Classification->Toggle;
      unsigned Diff = Result[0] ^ Result[1];
      Instruction::CastOps MaskCast =
          Diff == 1 ? Instruction::ZExt : Instruction::SExt;
      bool NeedsAnd = Diff != 1 && Diff != 255;
      auto ResultCost = [&](unsigned Class, VectorType *Bytes) {
        auto *Preds = CmpInst::makeCmpResultType(Bytes);
        if (IsPredicate)
          return std::pair{Result[Class]
                               ? InstructionCost(0)
                               : TTI.getArithmeticInstrCost(Instruction::Xor,
                                                            Preds, CostKind),
                           false};
        auto SelectCost =
            TTI.getCmpSelInstrCost(Instruction::Select, Bytes, Preds,
                                   ICmpInst::BAD_ICMP_PREDICATE, CostKind);
        ElementCount VF = Bytes->getElementCount();
        // When a fixed-width select is costed like scalarization, consider
        // forming the result as False ^ (sext(Condition) & (True ^ False)).
        if (VF.isScalable() || SelectCost <= VF.getKnownMinValue())
          return std::pair{SelectCost, false};
        auto MaskCost = TTI.getCastInstrCost(
            MaskCast, Bytes, Preds, TTI::CastContextHint::None, CostKind);
        if (NeedsAnd)
          MaskCost +=
              TTI.getArithmeticInstrCost(Instruction::And, Bytes, CostKind);
        if (Result[1 - Class])
          MaskCost +=
              TTI.getArithmeticInstrCost(Instruction::Xor, Bytes, CostKind);
        return MaskCost.isValid() && MaskCost < SelectCost
                   ? std::pair{MaskCost, true}
                   : std::pair{SelectCost, false};
      };

      auto GetRangeTest = [](ByteClassification::Range Run, bool Signed) {
        constexpr unsigned SignBit = NumBytes / 2;
        unsigned Begin = Run.Begin, End = Run.End;
        if (End == Begin + 1)
          return std::tuple{ICmpInst::ICMP_EQ, 0u, Begin};
        if (End == NumBytes)
          return std::tuple{ICmpInst::ICMP_UGE, 0u, Begin};
        unsigned Width = End - Begin;
        if (Signed && Begin)
          // Flipping the sign bit of the offset also flips the sign bit of
          // the difference. This implements the unsigned range test.
          return std::tuple{ICmpInst::ICMP_SLT, Begin ^ SignBit, Width ^ SignBit};
        return std::tuple{ICmpInst::ICMP_ULT, Begin, Width};
      };
      auto RangeCost = [&](unsigned Class, ElementCount VF,
                           ArrayRef<ByteClassification::Range> Runs,
                           bool Signed) -> InstructionCost {
        if (Runs.size() > MaxRanges)
          return InstructionCost::getInvalid();
        auto *Bytes = VectorType::get(ByteTy, VF);
        auto *Preds = CmpInst::makeCmpResultType(Bytes);
        InstructionCost Cost = 0;
        for (auto Run : Runs) {
          auto [Pred, Offset, Bound] = GetRangeTest(Run, Signed);
          if (Run.IgnoredBit)
            Cost +=
                TTI.getArithmeticInstrCost(Instruction::And, Bytes, CostKind);
          if (Offset)
            Cost +=
                TTI.getArithmeticInstrCost(Instruction::Sub, Bytes, CostKind);
          Cost += TTI.getCmpSelInstrCost(Instruction::ICmp, Bytes, Preds, Pred,
                                         CostKind);
        }
        if (Runs.empty())
          return Cost;
        Cost += (Runs.size() - 1) *
                TTI.getArithmeticInstrCost(Instruction::Or, Preds, CostKind);
        Cost += ResultCost(Class, Bytes).first;
        if (Toggle)
          Cost += TTI.getArithmeticInstrCost(Instruction::Xor, Bytes, CostKind);
        return Cost;
      };

      auto ChosenRanges = Ranges;
      std::array<bool, 2> UseSigned{};
      for (unsigned Class : {0u, 1u}) {
        auto &Best = ChosenRanges[Class];
        auto BestCost = RangeCost(Class, Range.Start, Best, /*Signed=*/false);
        if (Load != WiderCountLoad)
          continue;
        auto TryRangeForm = [&](ArrayRef<ByteClassification::Range> Candidate,
                                bool Signed) {
          auto Cost = RangeCost(Class, Range.Start, Candidate, Signed);
          if (Cost.isValid() && (!BestCost.isValid() || Cost < BestCost)) {
            BestCost = Cost;
            Best.assign(Candidate.begin(), Candidate.end());
            UseSigned[Class] = Signed;
          }
        };
        ArrayRef<ByteClassification::Range> Original = Ranges[Class];
        TryRangeForm(Original, /*Signed=*/true);

        // Fold identical runs that differ by one bit of the input. The lower
        // run must stay in a single block with that bit clear, so clearing it
        // selects exactly the two original runs.
        for (unsigned I = 0; I != Original.size(); ++I) {
          const auto &Run = Original[I];
          for (unsigned J = I + 1; J != Original.size(); ++J) {
            const auto &Other = Original[J];
            unsigned Bit = Run.Begin ^ Other.Begin;
            if (!isPowerOf2_32(Bit) || (Run.Begin ^ (Run.End - 1)) >= Bit ||
                Run.End - Run.Begin != Other.End - Other.Begin)
              continue;
            SmallVector<ByteClassification::Range, MaxRanges> Candidate(
                Original);
            Candidate[I].IgnoredBit = Bit;
            Candidate.erase(Candidate.begin() + J);
            TryRangeForm(Candidate, /*Signed=*/false);
            TryRangeForm(Candidate, /*Signed=*/true);
          }
        }
      }
      auto ChosenCost = [&](unsigned Class, ElementCount VF) {
        return RangeCost(Class, VF, ChosenRanges[Class], UseSigned[Class]);
      };
      unsigned Class = ChosenCost(0, Range.Start) < ChosenCost(1, Range.Start)
                           ? 0
                           : 1;
      auto LookupCost = TTI.getInstructionCost(Load, CostKind) +
                        TTI.getInstructionCost(Lookup->GEP, CostKind);
      if (!LookupCost.isValid())
        continue;
      bool UseMask =
          !ChosenRanges[Class].empty() &&
          ResultCost(Class, VectorType::get(ByteTy, Range.Start)).second;
      auto IsProfitable = [&](ElementCount VF) {
        if (IsDeferred &&
            ProfiledRunLength < estimateElementCount(VF, VScaleForTuning))
          return false;
        auto *Bytes = VectorType::get(ByteTy, VF);
        InstructionCost Cost = ChosenCost(Class, VF);
        InstructionCost PredicateCost = 0;
        if (Classification->FoldedPredicate && !AdditionalMember) {
          // The old plan would still perform these varying operations after
          // collecting the table results. Charge each once per vector.
          auto Pred = *FoldEqualZero ? ICmpInst::ICMP_EQ : ICmpInst::ICMP_NE;
          auto *Preds = CmpInst::makeCmpResultType(Bytes);
          PredicateCost = TTI.getCmpSelInstrCost(Instruction::ICmp, Bytes, Preds,
                                                Pred, CostKind);
          if (Mask != 255)
            PredicateCost +=
                TTI.getArithmeticInstrCost(Instruction::And, Bytes, CostKind);
        }
        Align Alignment = Load->getAlign();
        bool HasGather = TTI.isLegalMaskedGather(Bytes, Alignment) &&
                         !TTI.forceScalarizeMaskedGather(Bytes, Alignment);
        auto OriginalCost = LookupCost * VF.getKnownMinValue() + PredicateCost;
        if (!HasGather && !VF.isScalable() && !IsDeferred &&
            !TableLoad.isMasked() && Classification->FoldedPredicate &&
            !AdditionalMember && !Byte->isDefinedOutsideLoopRegions() &&
            !TTI.supportsEfficientVectorElementLoadStore())
          // The vector predicate needs the results of the scalarized table
          // loads packed into a single byte vector.
          OriginalCost += TTI.getScalarizationOverhead(
              Bytes, APInt::getAllOnes(VF.getFixedValue()), /*Insert=*/true,
              /*Extract=*/false, CostKind, /*ForPoisonSrc=*/true, {},
              TTI::VectorInstrContext::Load);
        if (!Cost.isValid() || !OriginalCost.isValid() ||
            TTI.getNumberOfParts(Bytes) != 1 ||
            (!ChosenRanges[Class].empty() &&
             UseMask != ResultCost(Class, Bytes).second) ||
            Cost >= OriginalCost)
          return false;

        if (HasGather) {
          MemIntrinsicCostAttributes Gather(Intrinsic::masked_gather, Bytes,
                                            Lookup->GEP, TableLoad.isMasked(),
                                            Alignment, Load);
          InstructionCost GatherCost =
              TTI.getMemIntrinsicInstrCost(Gather, CostKind);
          if (GatherCost.isValid() && Cost >= GatherCost + PredicateCost)
            return false;
        }
        return true;
      };
      if (!LoopVectorizationPlanner::getDecisionAndClampRange(IsProfitable,
                                                              Range))
        continue;

      VPBuilder B(Root);
      auto Constant = [&](unsigned N) {
        return Plan.getConstantInt(ByteTy, N);
      };
      auto Widen = [&](unsigned Opcode, ArrayRef<VPValue *> Ops,
                       const VPIRFlags &Flags = VPIRFlags()) {
        auto *R = B.insert(
            new VPWidenRecipe(Opcode, Ops, Flags, {}, Root->getDebugLoc()));
        R->setExecutionFrequency(Root->getExecutionFrequency(),
                                 Plan.getContext());
        return R;
      };
      // A lookup through an undef but in-bounds byte index can return one
      // concrete table entry. Freeze the byte so that comparisons and
      // downstream users of the classification agree on that entry.
      if (!ChosenRanges[Class].empty() || Toggle)
        Byte = Widen(Instruction::Freeze, Byte);
      VPValue *Condition = nullptr;
      for (auto Run : ChosenRanges[Class]) {
        auto [Pred, Offset, Bound] = GetRangeTest(Run, UseSigned[Class]);
        VPValue *Input = Byte;
        if (Run.IgnoredBit)
          Input = Widen(Instruction::And,
                        {Input, Constant((NumBytes - 1) ^ Run.IgnoredBit)});
        if (Offset)
          Input = Widen(Instruction::Sub, {Input, Constant(Offset)});
        VPValue *InRange =
            Widen(Instruction::ICmp, {Input, Constant(Bound)}, Pred);
        Condition =
            Condition ? Widen(Instruction::Or, {Condition, InRange}) : InRange;
      }
      VPValue *New =
          Plan.getConstantInt(Root->getScalarType(), Result[1 - Class]);
      if (Condition && IsPredicate) {
        New = Result[Class]
                  ? Condition
                  : Widen(Instruction::Xor, {Condition, Plan.getTrue()});
      } else if (Condition && UseMask) {
        auto *Cast = B.insert(new VPWidenCastRecipe(
            MaskCast, Condition, ByteTy, nullptr, {}, {}, Root->getDebugLoc()));
        Cast->setExecutionFrequency(Root->getExecutionFrequency(),
                                    Plan.getContext());
        VPValue *Bits = Cast;
        if (NeedsAnd)
          Bits = Widen(Instruction::And, {Bits, Constant(Diff)});
        New = Result[1 - Class] ? Widen(Instruction::Xor, {Bits, New}) : Bits;
      } else if (Condition) {
        New = Widen(Instruction::Select,
                    {Condition, Constant(Result[Class]), New});
      }
      if (Toggle)
        New = Widen(Instruction::Xor, {Byte, New});
      Root->replaceAllUsesWith(New);
      LoweredByteTableLoads.insert(Load);
      Changed = true;
    }
  }
  if (Changed)
    VPlanTransforms::removeDeadRecipes(Plan);
}

VPlanPtr LoopVectorizationPlanner::tryToBuildVPlan(VPlanPtr Plan,
                                                   VFRange &Range) {

  // For outer loops, the plan only needs basic recipe conversion and induction
  // live-out optimization; the full inner-loop recipe building below does not
  // apply (no widening decisions, interleave groups, reductions, etc.).
  if (Plan->isOuterLoop()) {
    for (ElementCount VF : Range)
      Plan->addVF(VF);
    if (!RUN_VPLAN_PASS(VPlanTransforms::tryToConvertVPInstructionsToVPRecipes,
                        *Plan, *TLI, PSE, OrigLoop))
      return nullptr;
    RUN_VPLAN_PASS(VPlanTransforms::optimizeInductionLiveOutUsers, *Plan, PSE,
                   OrigLoop);
    return Plan;
  }

  using namespace llvm::VPlanPatternMatch;
  SmallPtrSet<const InterleaveGroup<Instruction> *, 1> InterleaveGroups;

  // ---------------------------------------------------------------------------
  // Build initial VPlan: Scan the body of the loop in a topological order to
  // visit each basic block after having visited its predecessor basic blocks.
  // ---------------------------------------------------------------------------

  bool RequiresScalarEpilogueCheck =
      LoopVectorizationPlanner::getDecisionAndClampRange(
          [this](ElementCount VF) {
            return !CM->requiresScalarEpilogue(VF.isVector());
          },
          Range);
  // Update the branch in the middle block if a scalar epilogue is required.
  VPBasicBlock *MiddleVPBB = Plan->getMiddleBlock();
  if (!RequiresScalarEpilogueCheck && MiddleVPBB->getNumSuccessors() == 2) {
    auto *BranchOnCond = cast<VPInstruction>(MiddleVPBB->getTerminator());
    assert(MiddleVPBB->getSuccessors()[1] == Plan->getScalarPreheader() &&
           "second successor must be scalar preheader");
    BranchOnCond->setOperand(0, Plan->getFalse());
  }

  // Don't use getDecisionAndClampRange here, because we don't know the UF
  // so this function is better to be conservative, rather than to split
  // it up into different VPlans.
  // TODO: Consider using getDecisionAndClampRange here to split up VPlans.
  bool IVUpdateMayOverflow = false;
  for (ElementCount VF : Range)
    IVUpdateMayOverflow |= !isIndvarOverflowCheckKnownFalse(Opts, CM.get(), VF);

  TailFoldingStyle Style = CM->getTailFoldingStyle();
  // Use NUW for the induction increment if we proved that it won't overflow in
  // the vector loop or when not folding the tail. In the later case, we know
  // that the canonical induction increment will not overflow as the vector trip
  // count is >= increment and a multiple of the increment.
  VPRegionBlock *LoopRegion = Plan->getVectorLoopRegion();
  bool HasNUW = !IVUpdateMayOverflow || Style == TailFoldingStyle::None;
  if (!HasNUW) {
    auto *IVInc =
        LoopRegion->getExitingBasicBlock()->getTerminator()->getOperand(0);
    assert(match(IVInc,
                 m_VPInstruction<Instruction::Add>(
                     m_Specific(LoopRegion->getCanonicalIV()), m_VPValue())) &&
           "Did not find the canonical IV increment");
    LoopRegion->clearCanonicalIVNUW(cast<VPInstruction>(IVInc));
  }

  // ---------------------------------------------------------------------------
  // Pre-construction: record ingredients whose recipes we'll need to further
  // process after constructing the initial VPlan.
  // ---------------------------------------------------------------------------

  // For each interleave group which is relevant for this (possibly trimmed)
  // Range, add it to the set of groups to be later applied to the VPlan and add
  // placeholders for its members' Recipes which we'll be replacing with a
  // single VPInterleaveRecipe.
  for (InterleaveGroup<Instruction> *IG :
       CM->InterleaveInfo.getInterleaveGroups()) {
    auto ApplyIG = [IG, this](ElementCount VF) -> bool {
      bool Result = (VF.isVector() && // Query is illegal for VF == 1
                     CM->getWideningDecision(IG->getInsertPos(), VF) ==
                         LoopVectorizationCostModel::CM_Interleave);
      // For scalable vectors, the interleave factors must be <= 8 since we
      // require the (de)interleaveN intrinsics instead of shufflevectors.
      assert((!Result || !VF.isScalable() || IG->getFactor() <= 8) &&
             "Unsupported interleave factor for scalable vectors");
      return Result;
    };
    if (!getDecisionAndClampRange(ApplyIG, Range))
      continue;
    InterleaveGroups.insert(IG);
  }

  // ---------------------------------------------------------------------------
  // Construct wide recipes and apply predication for original scalar
  // VPInstructions in the loop.
  // ---------------------------------------------------------------------------
  VPRecipeBuilder RecipeBuilder(*Plan, Legal, *CM, Builder);

  if (!RUN_VPLAN_PASS(VPlanTransforms::widenCompressingPatterns, *Plan,
                      RecipeBuilder, *PSE.getSE()))
    return nullptr;

  RUN_VPLAN_PASS(VPlanTransforms::createInLoopReductionRecipes, *Plan,
                 Range.Start);

  VPCostContext CostCtx(*TLI, *Plan, *CM, Config);

  SmallPtrSet<const LoadInst *, 4> LoweredByteTableLoads;
  bool MustEliminateTableLoads =
      Range.Start.isVector() && hasDeferredByteTableLoads();
  const LoadInst *WiderLoad =
      Range.Start == WiderByteCountVF || Range.Start == FullByteCountVF
          ? CM->WiderByteCountTableLoad
          : nullptr;
  const LoadInst *CountLoad = nullptr;
  if (CM->UseEfficientByteCount)
    CountLoad = Range.Start == WiderByteCountVF.divideCoefficientBy(2)
                    ? CM->WiderByteCountTableLoad
                    : WiderLoad;
  if (!OrigLoop->getHeader()->getParent()->hasOptSize())
    RUN_VPLAN_PASS(lowerByteClassificationTables, *Plan, Range, TTI,
                   Config.CostKind, *OrigLoop, Config.getVScaleForTuning(),
                   DeferredByteTableLoads, LoweredByteTableLoads, CountLoad);

  if (WiderLoad && !LoweredByteTableLoads.contains(WiderLoad))
    return nullptr;

  // A deferred lookup must be classified and removed before we can select
  // this vector plan. The scalar plan remains available as a cost baseline.
  if (MustEliminateTableLoads &&
      !llvm::all_of(DeferredByteTableLoads, [&](const LoadInst *Load) {
        return LoweredByteTableLoads.contains(Load);
      }))
    return nullptr;

  if (MustEliminateTableLoads || WiderLoad)
    for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
             vp_depth_first_deep(Plan->getEntry())))
      for (VPRecipeBase &R : *VPBB) {
        if (R.getNumDefinedValues() != 1)
          continue;
        auto *Load = dyn_cast_if_present<LoadInst>(
            R.getVPSingleValue()->getUnderlyingValue());
        if (Load && (Load == WiderLoad || DeferredByteTableLoads.contains(Load)))
          return nullptr;
      }

  if (CountLoad && LoweredByteTableLoads.contains(CountLoad)) {
    // The selected byte count reduction adds groups of zero-or-one increments.
    // Reduce each group in the vector loop with a population count and keep
    // the running total in its original integer type.
    assert(Legal->getReductionVars().size() == 1 && "Expected a single count");
    const auto &Descriptor = Legal->getReductionVars().begin()->second;
    for (VPReductionPHIRecipe &Phi : make_early_inc_range(
             make_isa_range<VPReductionPHIRecipe>(
                 LoopRegion->getEntryBasicBlock()->phis()))) {
      if (Phi.isInLoop() || Phi.hasUsesOutsideReductionChain() ||
          Phi.getRecurrenceKind() != RecurKind::Add ||
          Phi.getScalarType() != Descriptor.getRecurrenceType())
        continue;
      auto *PhiTy = Phi.getScalarType();
      auto *PredTy = VectorType::get(Type::getInt1Ty(PhiTy->getContext()),
                                      Range.Start);
      auto *AccTy = VectorType::get(PhiTy, Range.Start);
      auto VecCost =
          TTI.getCastInstrCost(Instruction::ZExt, AccTy, PredTy,
                               TTI::CastContextHint::None, Config.CostKind) +
          TTI.getArithmeticInstrCost(Instruction::Add, AccTy, Config.CostKind);
      auto InLoopCost =
          TTI.getExtendedReductionCost(Instruction::Add, /*IsUnsigned=*/true,
                                       PhiTy, PredTy, /*FMF=*/{},
                                       Config.CostKind) +
          TTI.getArithmeticInstrCost(Instruction::Add, PhiTy, Config.CostKind);
      if (!InLoopCost.isValid() || !VecCost.isValid() || InLoopCost >= VecCost)
        continue;
      auto *NewPhi = new VPReductionPHIRecipe(
          cast<PHINode>(Phi.getUnderlyingValue()), RecurKind::Add,
          *Phi.getStartValue(), *Phi.getBackedgeValue(), RdxInLoop{}, Phi);
      NewPhi->insertBefore(&Phi);
      Phi.replaceAllUsesWith(NewPhi);
      Phi.eraseFromParent();
      RUN_VPLAN_PASS(VPlanTransforms::createInLoopReductionRecipes, *Plan,
                     Range.Start);
      break;
    }
  }

  if (Range.Start == FullByteCountVF && WiderLoad &&
      !any_of(make_isa_range<VPReductionPHIRecipe>(
                  LoopRegion->getEntryBasicBlock()->phis()),
              [](const VPReductionPHIRecipe &Phi) { return Phi.isInLoop(); }))
    return nullptr;

  RUN_VPLAN_PASS(VPlanTransforms::makeMemOpWideningDecisions, *Plan, Range,
                 RecipeBuilder, CostCtx);

  // Form interleave groups before scalarization decisions, so those see the
  // group's single address use.
  RUN_VPLAN_PASS(VPlanTransforms::createInterleaveGroups, *Plan,
                 InterleaveGroups, CM->isEpilogueAllowed());

  RUN_VPLAN_PASS(VPlanTransforms::makeScalarizationDecisions, *Plan, Range);

  // Widened calls may only use the first lane of some operands.
  if (RUN_VPLAN_PASS(VPlanTransforms::makeCallWideningDecisions, *Plan, Range,
                     RecipeBuilder, CostCtx))
    RUN_VPLAN_PASS(VPlanTransforms::makeScalarizationDecisions, *Plan, Range);

  RUN_VPLAN_PASS(VPlanTransforms::narrowInductionTruncates, *Plan, Range, TTI);

  // Convert remaining VPInstructions to widen or replicate recipes.
  // TODO: This legacy code should eventually be migrated to VPlan.
  VPBasicBlock *HeaderVPBB = LoopRegion->getEntryBasicBlock();
  for (VPBasicBlock *VPBB : VPBlockUtils::blocksOnly<VPBasicBlock>(
           vp_depth_first_shallow(HeaderVPBB))) {
    // All types but VPInstructions are already widened and don't need extra
    // processing. We process VPInstructions below.
    assert(
        all_of(
            make_range(VPBB->getFirstNonPhi(), VPBB->end()),
            IsaPred<VPWidenCanonicalIVRecipe, VPBlendRecipe, VPReductionRecipe,
                    VPReplicateRecipe, VPWidenLoadRecipe, VPWidenStoreRecipe,
                    VPWidenCallRecipe, VPWidenIntrinsicRecipe,
                    VPVectorPointerRecipe, VPVectorEndPointerRecipe,
                    VPHistogramRecipe, VPInterleaveRecipe,
                    VPWidenCastRecipe, VPWidenRecipe, VPInstruction>) &&
        "Unexpected recipe");
    for (VPInstruction &VPI :
         make_early_inc_range(make_isa_range<VPInstruction>(*VPBB))) {
      // We represent single-scalar casts directly as VPInstructions.
      if (Instruction::isCast(VPI.getOpcode()) &&
          vputils::onlyFirstLaneUsed(&VPI))
        continue;

      // Only VPInstructions with an underlying value need to be processed.
      if (!VPI.getUnderlyingValue())
        continue;

      Builder.setInsertPoint(&VPI);

      VPRecipeBase *Recipe =
          RecipeBuilder.tryToCreateWidenNonPhiRecipe(&VPI, Range);
      if (!Recipe)
        Recipe = RecipeBuilder.handleReplication(&VPI, Range);
      Builder.insert(Recipe);

      if (Recipe->getNumDefinedValues() == 1) {
        VPI.replaceAllUsesWith(Recipe->getVPSingleValue());
      } else {
        assert(Recipe->getNumDefinedValues() == 0 &&
               "Unexpected multidef recipe");
      }
      VPI.eraseFromParent();
    }
  }

  assert(isa<VPRegionBlock>(LoopRegion) &&
         !LoopRegion->getEntryBasicBlock()->empty() &&
         "entry block must be set to a VPRegionBlock having a non-empty entry "
         "VPBasicBlock");

  RUN_VPLAN_PASS(VPlanTransforms::adjustFirstOrderRecurrenceMiddleUsers, *Plan,
                 Range);

  // ---------------------------------------------------------------------------
  // Transform initial VPlan: Apply previously taken decisions, in order, to
  // bring the VPlan to its final state.
  // ---------------------------------------------------------------------------

  addReductionResultComputation(Plan, Range.Start);

  // Optimize FindIV reductions to use sentinel-based approach when possible.
  RUN_VPLAN_PASS(VPlanTransforms::optimizeFindIVReductions, *Plan, PSE,
                 *OrigLoop);
  RUN_VPLAN_PASS(VPlanTransforms::optimizeInductionLiveOutUsers, *Plan, PSE,
                 OrigLoop);

  // Apply mandatory transformation to handle reductions with multiple in-loop
  // uses if possible, bail out otherwise.
  if (!RUN_VPLAN_PASS(VPlanTransforms::handleMultiUseReductions, *Plan, ORE,
                      OrigLoop))
    return nullptr;
  // Apply mandatory transformation to handle FP maxnum/minnum reduction with
  // NaNs if possible, bail out otherwise.
  if (!RUN_VPLAN_PASS(VPlanTransforms::handleMaxMinNumReductions, *Plan))
    return nullptr;

  // Create whole-vector selects for find-last recurrences.
  if (!RUN_VPLAN_PASS(VPlanTransforms::handleFindLastReductions, *Plan))
    return nullptr;

  RUN_VPLAN_PASS(VPlanTransforms::removeBranchOnConst, *Plan, false);

  // Create partial reduction recipes for scaled reductions and transform
  // recipes to abstract recipes if it is legal and beneficial and clamp the
  // range for better cost estimation.
  RUN_VPLAN_PASS(VPlanTransforms::createPartialReductions, *Plan, CostCtx,
                 Range);
  RUN_VPLAN_PASS(VPlanTransforms::convertToAbstractRecipes, *Plan, CostCtx,
                 Range);

  // Convert memory recipes to strided access recipes if the strided access is
  // legal and profitable.
  RUN_VPLAN_PASS(VPlanTransforms::convertToStridedAccesses, *Plan, PSE,
                 *OrigLoop, CostCtx, Range);

  if (Legal->hasUncountableExitWithSideEffects())
    RUN_VPLAN_PASS(VPlanTransforms::expandMaskBeforeFirst, *Plan, CostCtx,
                   Range);

  // Ensure scalar VF plans only contain VF=1, as required by hasScalarVFOnly.
  if (Range.Start.isScalar())
    Range.End = Range.Start * 2;

  for (ElementCount VF : Range)
    Plan->addVF(VF);
  Plan->setName("Initial VPlan");

  RUN_VPLAN_PASS(VPlanTransforms::dropPoisonGeneratingRecipes, *Plan);

  if (CM->maskPartialAliasing())
    RUN_VPLAN_PASS(VPlanTransforms::attachAliasMaskToHeaderMask, *Plan);

  assert(verifyVPlanIsValid(*Plan) && "VPlan is invalid");
  return Plan;
}

void LoopVectorizationPlanner::addReductionResultComputation(
    VPlanPtr &Plan, ElementCount MinVF) {
  using namespace VPlanPatternMatch;
  VPRegionBlock *VectorLoopRegion = Plan->getVectorLoopRegion();
  VPBasicBlock *MiddleVPBB = Plan->getMiddleBlock();
  VPBasicBlock *LatchVPBB = VectorLoopRegion->getExitingBasicBlock();
  Builder.setInsertPoint(&*std::prev(std::prev(LatchVPBB->end())));
  VPBasicBlock::iterator IP = MiddleVPBB->getFirstNonPhi();
  VPValue *HeaderMask = Plan->getVectorLoopRegion()->getHeaderMask();
  for (VPRecipeBase &R : make_early_inc_range(
           Plan->getVectorLoopRegion()->getEntryBasicBlock()->phis())) {
    VPReductionPHIRecipe *PhiR = dyn_cast<VPReductionPHIRecipe>(&R);
    if (!PhiR)
      continue;

    // Clean up reductions that have become invariant.
    if (PhiR->getBackedgeValue() == PhiR) {
      PhiR->replaceAllUsesWith(PhiR->getStartValue());
      PhiR->eraseFromParent();
      continue;
    }

    RecurKind RecurrenceKind = PhiR->getRecurrenceKind();
    const RecurrenceDescriptor &RdxDesc = Legal->getRecurrenceDescriptor(
        cast<PHINode>(PhiR->getUnderlyingInstr()));
    Type *PhiTy = PhiR->getScalarType();

    // Convert a VPBlendRecipe backedge to a select.
    if (auto *Blend = dyn_cast<VPBlendRecipe>(PhiR->getBackedgeValue())) {
      if (Blend->getNumIncomingValues() == 2 &&
          Blend->getMask(0) == HeaderMask) {
        auto *Sel = VPBuilder(Blend).createSelect(
            Blend->getMask(0), Blend->getIncomingValue(0),
            Blend->getIncomingValue(1), {}, "", *Blend);
        Blend->replaceAllUsesWith(Sel);
        Blend->eraseFromParent();
      }
    }

    auto *OrigExitingVPV = PhiR->getBackedgeValue();
    auto *NewExitingVPV = OrigExitingVPV;

    // Remove the predicated select if the target doesn't want it.
    VPValue *V;
    if (!CM->usePredicatedReductionSelect(
            RecurrenceKind, PhiR->hasUsesOutsideReductionChain()) &&
        match(PhiR->getBackedgeValue(),
              m_Select(m_Specific(HeaderMask), m_VPValue(V), m_Specific(PhiR))))
      PhiR->setBackedgeValue(V);

    // We want code in the middle block to appear to execute on the location of
    // the scalar loop's latch terminator because: (a) it is all compiler
    // generated, (b) these instructions are always executed after evaluating
    // the latch conditional branch, and (c) other passes may add new
    // predecessors which terminate on this line. This is the easiest way to
    // ensure we don't accidentally cause an extra step back into the loop while
    // debugging.
    DebugLoc ExitDL = OrigLoop->getLoopLatch()->getTerminator()->getDebugLoc();

    // TODO: At the moment ComputeReductionResult also drives creation of the
    // bc.merge.rdx phi nodes, hence it needs to be created unconditionally here
    // even for in-loop reductions, until the reduction resume value handling is
    // also modeled in VPlan.
    VPInstruction *FinalReductionResult;
    VPBuilder::InsertPointGuard Guard(Builder);
    Builder.setInsertPoint(IP);
    // For AnyOf reductions, find the select among PhiR's users and convert
    // the reduction phi to operate on bools before creating the final
    // reduction result.
    if (RecurrenceDescriptor::isAnyOfRecurrenceKind(RecurrenceKind)) {
      auto *AnyOfSelect = findSingleUser<VPSingleDefRecipe>(
          PhiR,
          m_Select(m_Unless(m_Specific(HeaderMask)), m_VPValue(), m_VPValue()));
      VPValue *Start = PhiR->getStartValue();
      bool TrueValIsPhi = AnyOfSelect->getOperand(1) == PhiR;
      // NewVal is the non-phi operand of the select.
      VPValue *NewVal = TrueValIsPhi ? AnyOfSelect->getOperand(2)
                                     : AnyOfSelect->getOperand(1);

      // Adjust AnyOf reductions; replace the reduction phi for the selected
      // value with a boolean reduction phi node to check if the condition is
      // true in any iteration. The final value is selected by the final
      // ComputeReductionResult.
      VPValue *Cmp = AnyOfSelect->getOperand(0);
      // If the compare is checking the reduction PHI node, adjust it to check
      // the start value.
      if (VPRecipeBase *CmpR = Cmp->getDefiningRecipe())
        CmpR->replaceUsesOfWith(PhiR, PhiR->getStartValue());
      Builder.setInsertPoint(AnyOfSelect);

      // If the true value of the select is the reduction phi, the new value
      // is selected if the negated condition is true in any iteration.
      if (TrueValIsPhi)
        Cmp = Builder.createNot(Cmp);

      // Build a fresh i1 chain (phi, or, and i1 versions of any blend/select
      // the exiting value flows through).
      auto *NewPhiR =
          PhiR->cloneWithOperands(Plan->getFalse(), Plan->getFalse());
      NewPhiR->insertBefore(PhiR);
      VPValue *NewExiting = Builder.createOr(NewPhiR, Cmp);

      // The exiting value may flow through a chain of VPBlendRecipes and
      // select recipes (VPInstruction, VPWidenRecipe or VPReplicateRecipe with
      // Select opcode) before reaching OrigExitingVPV. Clone each chain link
      // in topological order so each clone refers to the already-rewritten i1
      // operands via Substitutions.
      DenseMap<VPValue *, VPValue *> Substitutions = {{AnyOfSelect, NewExiting},
                                                      {PhiR, NewPhiR}};
      std::function<void(VPSingleDefRecipe *)> CloneChain =
          [&](VPSingleDefRecipe *Old) {
            if (Substitutions.contains(Old))
              return;
            SmallVector<VPValue *> NewOps;
            for (VPValue *Op : Old->operands()) {
              if (isa<VPBlendRecipe>(Op) ||
                  match(Op, m_Select(m_VPValue(), m_VPValue(), m_VPValue())))
                CloneChain(cast<VPSingleDefRecipe>(Op));
              NewOps.push_back(Substitutions.lookup_or(Op, Op));
            }
            VPSingleDefRecipe *New;
            if (auto *B = dyn_cast<VPBlendRecipe>(Old))
              New = B->cloneWithOperands(NewOps);
            else if (auto *W = dyn_cast<VPWidenRecipe>(Old))
              New = W->cloneWithOperands(NewOps);
            else if (auto *Rep = dyn_cast<VPReplicateRecipe>(Old))
              New = Rep->cloneWithOperands(NewOps);
            else
              New = cast<VPInstruction>(Old)->cloneWithOperands(NewOps);
            New->insertBefore(Old);
            Substitutions[Old] = New;
          };

      if (OrigExitingVPV != AnyOfSelect) {
        CloneChain(cast<VPSingleDefRecipe>(OrigExitingVPV));
        NewExiting = Substitutions.lookup(OrigExitingVPV);
      }
      NewPhiR->setOperand(1, NewExiting);
      PhiR->replaceAllUsesWith(Plan->getPoison(PhiR->getScalarType()));

      Builder.setInsertPoint(IP);
      FinalReductionResult =
          Builder.createAnyOfReduction(NewExiting, NewVal, Start, ExitDL);
    } else {
      // If the vector reduction can be performed in a smaller type, we
      // truncate then extend the loop exit value to enable InstCombine to
      // evaluate the entire expression in the smaller type.
      VPValue *ReductionOp = NewExitingVPV;
      Instruction::CastOps ExtendOpc = Instruction::CastOpsEnd;
      if (MinVF.isVector() && PhiTy != RdxDesc.getRecurrenceType()) {
        assert(!PhiR->isInLoop() && "Unexpected truncated inloop reduction!");
        assert(!RecurrenceDescriptor::isMinMaxRecurrenceKind(RecurrenceKind) &&
               "Unexpected truncated min-max recurrence!");
        Type *RdxTy = RdxDesc.getRecurrenceType();
        ExtendOpc = RdxDesc.isSigned() ? Instruction::SExt : Instruction::ZExt;
        {
          VPBuilder::InsertPointGuard Guard(Builder);
          Builder.setInsertPoint(
              std::next(NewExitingVPV->getDefiningRecipe()->getIterator()));
          ReductionOp =
              Builder.createWidenCast(Instruction::Trunc, NewExitingVPV, RdxTy);
          VPWidenCastRecipe *Extnd =
              Builder.createWidenCast(ExtendOpc, ReductionOp, PhiTy);
          if (PhiR->getOperand(1) == NewExitingVPV)
            PhiR->setOperand(1, Extnd);
        }
      }

      VPIRFlags Flags(RecurrenceKind, PhiR->isOrdered(), PhiR->isInLoop(),
                      PhiR->getFastMathFlagsOrNone());
      auto CreateResult = [&](VPValue *V) {
        VPInstruction *Res = Builder.createNaryOp(
            VPInstruction::ComputeReductionResult, {V}, Flags, ExitDL);
        if (ExtendOpc != Instruction::CastOpsEnd)
          Res = Builder.createScalarCast(ExtendOpc, Res, PhiTy, {});
        return Res;
      };
      FinalReductionResult = CreateResult(ReductionOp);

      // On early exits, lanes up to and including the exiting lane use the
      // updated accumulators, the other lanes the phi.
      for (VPUser *U : to_vector(OrigExitingVPV->users())) {
        VPValue *Lane;
        if (!match(U, m_ExtractLane(
                          m_VPValue(Lane, m_FirstActiveLane(m_VPValue())),
                          m_Specific(OrigExitingVPV))))
          continue;
        auto *ExtractR = cast<VPInstruction>(U);
        Builder.setInsertPoint(ExtractR);
        Type *LaneTy = Lane->getScalarType();
        VPValue *One = Plan->getConstantInt(LaneTy, 1);
        VPValue *Mask = Builder.createNaryOp(
            VPInstruction::WideActiveLaneMask,
            {Plan->getZero(LaneTy), Builder.createAdd(Lane, One), One});
        Mask = Builder.createNaryOp(VPInstruction::ExtractVectorForPart,
                                    {Mask, Plan->getConstantInt(64, 0)});
        VPValue *Blend = Builder.createSelect(Mask, OrigExitingVPV, PhiR);
        if (ExtendOpc != Instruction::CastOpsEnd)
          Blend = Builder.createWidenCast(Instruction::Trunc, Blend,
                                          RdxDesc.getRecurrenceType());
        ExtractR->replaceAllUsesWith(CreateResult(Blend));
        ExtractR->eraseFromParent();
      }
    }

    // Update all users in the middle block, which computes the final result.
    // Also replace redundant extracts.
    for (auto *U : to_vector(OrigExitingVPV->users())) {
      auto *Parent = cast<VPRecipeBase>(U)->getParent();
      if (FinalReductionResult == U || Parent->getParent())
        continue;
      if (Parent != MiddleVPBB) {
        assert(match(U, m_Select(m_VPValue(), m_Specific(OrigExitingVPV),
                                 m_Specific(PhiR))) &&
               "only users outside middle block must be blends created above");
        continue;
      }
      // Skip ComputeReductionResult and FindIV reductions when they are not the
      // final result.
      if (match(U, m_VPInstruction<VPInstruction::ComputeReductionResult>()) ||
          (RecurrenceDescriptor::isFindIVRecurrenceKind(RecurrenceKind) &&
           match(U, m_VPInstruction<Instruction::ICmp>())))
        continue;
      U->replaceUsesOfWith(OrigExitingVPV, FinalReductionResult);

      // Look through ExtractLastPart.
      if (match(U, m_ExtractLastPart(m_VPValue())))
        U = cast<VPInstruction>(U)->getSingleUser();

      if (match(U, m_CombineOr(m_ExtractLane(m_VPValue(), m_VPValue()),
                               m_ExtractLastLane(m_VPValue()))))
        cast<VPInstruction>(U)->replaceAllUsesWith(FinalReductionResult);
    }

    RecurKind RK = PhiR->getRecurrenceKind();
    if ((!RecurrenceDescriptor::isAnyOfRecurrenceKind(RK) &&
         !RecurrenceDescriptor::isFindIVRecurrenceKind(RK) &&
         !RecurrenceDescriptor::isMinMaxRecurrenceKind(RK) &&
         !RecurrenceDescriptor::isFindLastRecurrenceKind(RK))) {
      VPBuilder PHBuilder(Plan->getVectorPreheader());
      VPValue *Iden = Plan->getOrAddLiveIn(
          getRecurrenceIdentity(RK, PhiTy, PhiR->getFastMathFlagsOrNone()));
      auto *ScaleFactorVPV = Plan->getConstantInt(32, 1);
      VPValue *StartV = PHBuilder.createNaryOp(
          VPInstruction::ReductionStartVector,
          {PhiR->getStartValue(), Iden, ScaleFactorVPV}, *PhiR);
      PhiR->setOperand(0, StartV);
    }
  }

  RUN_VPLAN_PASS(VPlanTransforms::clearReductionWrapFlags, *Plan);
}

void LoopVectorizationPlanner::attachRuntimeChecks(
    VPlan &Plan, GeneratedRTChecks &RTChecks, ElementCount VF, unsigned UF,
    bool HasBranchWeights) const {
  const auto &[SCEVCheckCond, SCEVCheckBlock] = RTChecks.getSCEVChecks();
  if (SCEVCheckBlock && SCEVCheckBlock->hasNPredecessors(0)) {
    assert((!Config.OptForSize ||
            Config.getHints().getForce() == LoopVectorizeHints::FK_Enabled) &&
           "Cannot SCEV check stride or overflow when optimizing for size");
    RUN_VPLAN_PASS(VPlanTransforms::attachCheckBlock, Plan, SCEVCheckCond,
                   SCEVCheckBlock, HasBranchWeights);
  }
  const auto &[MemCheckCond, MemCheckBlock] = RTChecks.getMemRuntimeChecks();
  if (MemCheckBlock && MemCheckBlock->hasNPredecessors(0)) {
    // VPlan-native path does not do any analysis for memory runtime checks
    // currently.
    assert((!Opts.enable_vplan_native_path || !Plan.isOuterLoop()) &&
           "Memory runtime checks are not supported for outer loops yet");

    if (Config.OptForSize) {
      assert(
          Config.getHints().getForce() == LoopVectorizeHints::FK_Enabled &&
          "Cannot emit memory checks when optimizing for size, unless forced "
          "to vectorize.");
      ORE->emit([&]() {
        return OptimizationRemarkAnalysis(DEBUG_TYPE, "VectorizationCodeSize",
                                          OrigLoop->getStartLoc(),
                                          OrigLoop->getHeader())
               << "Code-size may be reduced by not forcing "
                  "vectorization, or by source-code modifications "
                  "eliminating the need for runtime checks "
                  "(e.g., adding 'restrict').";
      });
    }
    const auto &RtPtrChecking = *Legal->getRuntimePointerChecking();
    // Erase the temporary IR before recipe expansion can reuse its values.
    RTChecks.eraseMemCheckBlock();
    RUN_VPLAN_PASS(VPlanTransforms::attachMemoryChecks, Plan, RtPtrChecking,
                   OrigLoop, *PSE.getSE(), VF, UF, HasBranchWeights);
  }
}

void LoopVectorizationPlanner::addMinimumIterationCheck(
    VPlan &Plan, const VPlan &GuardedPlan, ElementCount VF, unsigned UF,
    ElementCount MinProfitableTripCount) const {
  const uint32_t *BranchWeights =
      hasBranchWeightMD(*OrigLoop->getLoopLatch()->getTerminator())
          ? &MinItersBypassWeights[0]
          : nullptr;
  RUN_VPLAN_PASS(VPlanTransforms::addMinimumIterationCheck, Plan, VF, UF,
                 MinProfitableTripCount, GuardedPlan.requiresScalarEpilogue(),
                 GuardedPlan.hasTailFolded(), OrigLoop, BranchWeights,
                 OrigLoop->getLoopPredecessor()->getTerminator()->getDebugLoc(),
                 PSE, Plan.getEntry());
}

// Determine how to lower the epilogue, which depends on 1) optimising
// for minimum code-size, 2) tail-folding compiler options, 3) loop
// hints forcing tail-folding, and 4) a TTI hook that analyses whether the loop
// is suitable for tail-folding.
// This function determines epilogue lowering for the main vector loop while
// epilogue lowering for the tail-folded epilogue path will be handled
// separately in getEpilogueTailLowering.
static EpilogueLowering
getEpilogueLowering(const VectorizeOptions &Opts, LoopVectorizeHints &Hints,
                    bool OptForSize, TargetTransformInfo *TTI,
                    TargetLibraryInfo *TLI, LoopVectorizationLegality &LVL,
                    InterleavedAccessInfo *IAI) {
  // 1) OptSize takes precedence over all other options, i.e. if this is set,
  // don't look at hints or options, and don't request an epilogue.
  if (OptForSize)
    return CM_EpilogueNotAllowedOptSize;

  // 2) If set, obey the directives
  if (Opts.tail_folding_policy) {
    switch (*Opts.tail_folding_policy) {
    case TailFoldingPolicyTy::None:
      return CM_EpilogueAllowed;
    case TailFoldingPolicyTy::PreferFoldTail:
      return CM_EpilogueNotNeededFoldTail;
    case TailFoldingPolicyTy::MustFoldTail:
      return CM_EpilogueNotAllowedFoldTail;
    };
  }

  // 3) If set, obey the hints
  switch (Hints.getPredicate()) {
  case LoopVectorizeHints::FK_Enabled:
    return CM_EpilogueNotNeededFoldTail;
  case LoopVectorizeHints::FK_Disabled:
    return CM_EpilogueAllowed;
  };

  // 4) if the TTI hook indicates this is profitable, request tail-folding.
  TailFoldingInfo TFI(TLI, &LVL, IAI);
  if (TTI->preferTailFoldingOverEpilogue(&TFI))
    return CM_EpilogueNotNeededFoldTail;

  return CM_EpilogueAllowed;
}

// Emit a remark if there are stores to floats that required a floating point
// extension. If the vectorized loop was generated with floating point there
// will be a performance penalty from the conversion overhead and the change in
// the vector width.
static void checkMixedPrecision(Loop *L, OptimizationRemarkEmitter *ORE) {
  SmallVector<Instruction *, 4> Worklist;
  for (BasicBlock *BB : L->getBlocks()) {
    for (Instruction &Inst : *BB) {
      if (auto *S = dyn_cast<StoreInst>(&Inst)) {
        if (S->getValueOperand()->getType()->isFloatTy())
          Worklist.push_back(S);
      }
    }
  }

  // Traverse the floating point stores upwards searching, for floating point
  // conversions.
  SmallPtrSet<const Instruction *, 4> Visited;
  SmallPtrSet<const Instruction *, 4> EmittedRemark;
  while (!Worklist.empty()) {
    auto *I = Worklist.pop_back_val();
    if (!L->contains(I))
      continue;
    if (!Visited.insert(I).second)
      continue;

    // Emit a remark if the floating point store required a floating
    // point conversion.
    // TODO: More work could be done to identify the root cause such as a
    // constant or a function return type and point the user to it.
    if (isa<FPExtInst>(I) && EmittedRemark.insert(I).second)
      ORE->emit([&]() {
        return OptimizationRemarkAnalysis(LV_NAME, "VectorMixedPrecision",
                                          I->getDebugLoc(), L->getHeader())
               << "floating point conversion changes vector width. "
               << "Mixed floating point precision requires an up/down "
               << "cast that will negatively impact performance.";
      });

    for (Use &Op : I->operands())
      if (auto *OpI = dyn_cast<Instruction>(Op))
        Worklist.push_back(OpI);
  }
}

/// For loops with uncountable early exits, find the cost of doing work when
/// exiting the loop early, such as calculating the final exit values of
/// variables used outside the loop. The loop leaves through at most one of the
/// vector.early.exit blocks, so return the maximum of their costs.
/// TODO: This is currently overly pessimistic because the loop may not take
/// the early exit, but better to keep this conservative for now. In future,
/// it might be possible to relax this by using branch probabilities.
static InstructionCost calculateEarlyExitCost(VPCostContext &CostCtx,
                                              VPlan &Plan, ElementCount VF) {
  InstructionCost Cost = 0;
  for (auto *ExitVPBB : Plan.getExitBlocks()) {
    for (auto *PredVPBB : ExitVPBB->getPredecessors()) {
      // If the predecessor is not the middle.block, then it must be the
      // vector.early.exit block, which may contain work to calculate the exit
      // values of variables used outside the loop.
      if (PredVPBB != Plan.getMiddleBlock()) {
        LLVM_DEBUG(dbgs() << "Calculating cost of work in exit block "
                          << PredVPBB->getName() << ":\n");
        Cost = std::max(Cost, PredVPBB->cost(VF, CostCtx));
      }
    }
  }
  return Cost;
}

/// This function determines whether or not it's still profitable to vectorize
/// the loop given the extra work we have to do outside of the loop:
///  1. Perform the runtime checks before entering the loop to ensure it's safe
///     to vectorize.
///  2. In the case of loops with uncountable early exits, we may have to do
///     extra work when exiting the loop early, such as calculating the final
///     exit values of variables used outside the loop.
///  3. The middle block.
static bool isOutsideLoopWorkProfitable(GeneratedRTChecks &Checks,
                                        VectorizationFactor &VF, Loop *L,
                                        PredicatedScalarEvolution &PSE,
                                        VPCostContext &CostCtx, VPlan &Plan,
                                        EpilogueLowering SEL,
                                        std::optional<unsigned> VScale) {
  InstructionCost RtC = Checks.getCost();
  if (!RtC.isValid())
    return false;

  // When interleaving only scalar and vector cost will be equal, which in turn
  // would lead to a divide by 0. Fall back to hard threshold.
  if (VF.Width.isScalar()) {
    // TODO: Should we rename VectorizeMemoryCheckThreshold?
    if (RtC > VectorizerParams::VectorizeMemoryCheckThreshold) {
      LLVM_DEBUG(
          dbgs()
          << "LV: Interleaving only is not profitable due to runtime checks\n");
      return false;
    }
    return true;
  }

  // The scalar cost should only be 0 when vectorizing with a user specified
  // VF/IC. In those cases, runtime checks should always be generated.
  uint64_t ScalarC = VF.ScalarCost.getValue();
  if (ScalarC == 0)
    return true;

  // The vector loop is left through either a vector.early.exit block or the
  // middle block, so add the cost of the more expensive of the two.
  InstructionCost EarlyExitCost =
      calculateEarlyExitCost(CostCtx, Plan, VF.Width);
  InstructionCost MiddleCost = Plan.getMiddleBlock()->cost(VF.Width, CostCtx);
  InstructionCost TotalCost = RtC + std::max(EarlyExitCost, MiddleCost);

  // First, compute the minimum iteration count required so that the vector
  // loop outperforms the scalar loop.
  //  The total cost of the scalar loop is
  //   ScalarC * TC
  //  where
  //  * TC is the actual trip count of the loop.
  //  * ScalarC is the cost of a single scalar iteration.
  //
  //  The total cost of the vector loop is
  //    TotalCost + VecC * (TC / VF) + EpiC
  //  where
  //  * TotalCost is the sum of the costs of
  //    - the generated runtime checks, i.e. RtC
  //    - the most expensive way of leaving the vector loop, i.e. the maximum
  //      of the costs of the middle block and, for loops with uncountable
  //      early exits, the vector.early.exit blocks.
  //  * VecC is the cost of a single vector iteration.
  //  * TC is the actual trip count of the loop
  //  * VF is the effective vectorization factor, i.e. the number of original
  //    iterations processed per vector iteration
  //  * EpiCost is the cost of the generated epilogue, including the cost
  //    of the remaining scalar operations.
  //
  // Vectorization is profitable once the total vector cost is less than the
  // total scalar cost:
  //   TotalCost + VecC * (TC / VF) + EpiC <  ScalarC * TC
  //
  // Now we can compute the minimum required trip count TC as
  //   VF * (TotalCost + EpiC) / (ScalarC * VF - VecC) < TC
  //
  // For now we assume the epilogue cost EpiC = 0 for simplicity. Note that
  // the computations are performed on doubles, not integers and the result
  // is rounded up, hence we get an upper estimate of the TC.
  unsigned IntVF = estimateElementCount(Plan.getEffectiveVF(VF.Width), VScale);
  uint64_t Div = ScalarC * IntVF - VF.Cost.getValue();
  uint64_t MinTC1 =
      Div == 0 ? 0 : divideCeil(TotalCost.getValue() * IntVF, Div);

  // Second, compute a minimum iteration count so that the cost of the
  // runtime checks is only a fraction of the total scalar loop cost. This
  // adds a loop-dependent bound on the overhead incurred if the runtime
  // checks fail. In case the runtime checks fail, the cost is RtC + ScalarC
  // * TC. To bound the runtime check to be a fraction 1/X of the scalar
  // cost, compute
  //   RtC < ScalarC * TC * (1 / X)  ==>  RtC * X / ScalarC < TC
  uint64_t MinTC2 = divideCeil(RtC.getValue() * 10, ScalarC);

  // Now pick the larger minimum. If it is not a multiple of VF and an epilogue
  // is allowed, choose the next closest multiple of VF. This should partly
  // compensate for ignoring the epilogue cost.
  uint64_t MinTC = std::max(MinTC1, MinTC2);
  if (SEL == CM_EpilogueAllowed)
    MinTC = alignTo(MinTC, IntVF);
  VF.MinProfitableTripCount = ElementCount::getFixed(MinTC);

  LLVM_DEBUG(
      dbgs() << "LV: Minimum required TC for runtime checks to be profitable:"
             << VF.MinProfitableTripCount << "\n");

  // Skip vectorization if the expected trip count is less than the minimum
  // required trip count.
  if (auto ExpectedTC = getSmallBestKnownTC(CostCtx.Opts, PSE, L)) {
    if (ElementCount::isKnownLT(*ExpectedTC, VF.MinProfitableTripCount)) {
      LLVM_DEBUG(dbgs() << "LV: Vectorization is not beneficial: expected "
                           "trip count < minimum profitable VF ("
                        << *ExpectedTC << " < " << VF.MinProfitableTripCount
                        << ")\n");

      return false;
    }
  }
  return true;
}

LoopVectorizePass::LoopVectorizePass(LoopVectorizeOptions Opts)
    : InterleaveOnlyWhenForced(Opts.InterleaveOnlyWhenForced),
      VectorizeOnlyWhenForced(Opts.VectorizeOnlyWhenForced) {}

/// ResumeForEpilogue markers in the main plan, used by the epilogue plan.
struct MainPlanResumeMarkers {
  VPInstruction *VectorTC;
  SmallVector<VPInstruction *> ResumeValues;
};

/// Prepare \p MainPlan for vectorizing the main vector loop during epilogue
/// vectorization.
static MainPlanResumeMarkers preparePlanForMainVectorLoop(VPlan &MainPlan) {
  using namespace VPlanPatternMatch;
  // When vectorizing the epilogue, FindFirstIV & FindLastIV reductions can
  // introduce multiple uses of undef/poison. If the reduction start value may
  // be undef or poison it needs to be frozen and the frozen start has to be
  // used when computing the reduction result. We also need to use the frozen
  // value in the resume phi generated by the main vector loop, as this is also
  // used to compute the reduction result after the epilogue vector loop. The
  // epilogue plan re-uses the frozen values.
  VPBuilder Builder(MainPlan.getEntry());
  for (VPInstruction &VPI :
       make_isa_range<VPInstruction>(*MainPlan.getMiddleBlock())) {
    VPValue *OrigStart;
    if (!match(&VPI, m_FindIVResult(m_VPValue(), m_VPValue(OrigStart))))
      continue;
    if (isGuaranteedNotToBeUndefOrPoison(OrigStart->getLiveInIRValue()))
      continue;
    VPInstruction *Freeze = Builder.createFreeze(OrigStart, {}, "fr");
    VPI.setOperand(2, Freeze);
    OrigStart->replaceUsesWithIf(Freeze, IsaPred<VPPhi>);
  }

  VPValue *VectorTC = nullptr;
  auto *Term =
      MainPlan.getVectorLoopRegion()->getExitingBasicBlock()->getTerminator();
  [[maybe_unused]] bool MatchedTC =
      match(Term, m_BranchOnCount(m_VPValue(), m_VPValue(VectorTC)));
  assert(MatchedTC && "must match vector trip count");

  VPBasicBlock *MiddleVPBB = MainPlan.getMiddleBlock();
  VPBuilder MiddleBuilder(MiddleVPBB->getFirstNonPhi());
  VPInstruction *VectorTCMarker = MiddleBuilder.createNaryOp(
      VPInstruction::ResumeForEpilogue,
      {VectorTC, MainPlan.getZero(VectorTC->getScalarType())});

  // Replace the resume phis of the VPIRPhis in the scalar header of the main
  // plan by ResumeForEpilogue instructions for their incoming values and return
  // them so they can be used as resume values when vectorizing the epilogue.
  // The epilogue plan creates the resume phis after the main plan executed.
  VPRecipeBase *MiddleTerm = MiddleVPBB->getTerminator();
  MiddleBuilder.setInsertPoint(MiddleTerm ? MiddleTerm->getIterator()
                                          : MiddleVPBB->end());
  auto ResumeValues = to_vector(
      map_range(MainPlan.getScalarHeader()->phis(), [&](VPRecipeBase &R) {
        auto *ResumePhi = cast<VPPhi>(R.getOperand(0));
        assert(ResumePhi->getNumIncoming() == 2 &&
               ResumePhi->getIncomingBlock(0) == MiddleVPBB &&
               "expected resume phi merging middle block and bypass value");
        return MiddleBuilder.createNaryOp(VPInstruction::ResumeForEpilogue,
                                          ResumePhi->operands());
      }));
  for (VPPhi &ResumePhi : make_early_inc_range(
           map_range(MainPlan.getScalarPreheader()->phis(), CastTo<VPPhi>))) {
    ResumePhi.replaceAllUsesWith(ResumePhi.getOperand(1));
    ResumePhi.eraseFromParent();
  }
  return {VectorTCMarker, std::move(ResumeValues)};
}

/// Prepare \p Plan for vectorizing the epilogue loop. That is, re-use expanded
/// SCEVs from \p ExpandedSCEVs and set resume values for header recipes.
static void preparePlanForEpilogueVectorLoop(
    VPlan &MainPlan, VPlan &Plan, const SCEV2ValueTy &ExpandedSCEVs,
    ElementCount MainLoopVF, unsigned MainLoopUF, ElementCount EpilogueVF,
    VFSelectionContext &Config, ScalarEvolution &SE,
    const MainPlanResumeMarkers &Markers, VPBasicBlock *MainCheck) {
  // Build a map from the scalar-header PHI to the ResumeForEpilogue markers
  // from the main plan.
  // TODO: Replace the IR PHI key.
  DenseMap<PHINode *, VPInstruction *> IRPhiToResumeForEpi;
  for (auto [HeaderPhi, ResumeForEpi] :
       zip_equal(MainPlan.getScalarHeader()->phis(), Markers.ResumeValues))
    IRPhiToResumeForEpi[&cast<VPIRPhi>(HeaderPhi).getIRPhi()] = ResumeForEpi;
  VPIRBasicBlock *EpilogueCheck = RUN_VPLAN_PASS(
      VPlanTransforms::modelGeneratedMainLoopBlocks, Plan, MainPlan, MainCheck);
  VPRegionBlock *VectorLoop = Plan.getVectorLoopRegion();
  VPBasicBlock *Header = VectorLoop->getEntryBasicBlock();
  Header->setName("vec.epilog.vector.body");

  // When skipping the epilogue vector loop, the scalar loop resumes at the
  // values computed by the main vector loop.
  for (auto [R, ResumeForEpi] :
       zip_equal(Plan.getScalarHeader()->phis(), Markers.ResumeValues)) {
    // A tail-folded epilogue's middle block never branches to the scalar
    // preheader, so it has no resume phis and the scalar loop starts at the
    // original start values. The epilogue check never skips a tail-folded
    // epilogue either, so there is no resume value to set.
    auto *ResumePhi = dyn_cast<VPPhi>(R.getOperand(0));
    if (!ResumePhi) {
      assert(Plan.hasTailFolded() &&
             "expected resume phis unless the epilogue is tail-folded");
      continue;
    }
    ResumePhi->setIncomingValueForBlock(
        EpilogueCheck, Plan.getOrAddLiveIn(ResumeForEpi->getUnderlyingValue()));
  }

  VPBasicBlock *VectorPH = Plan.getVectorPreheader();
  assert(VectorPH->getNumPredecessors() == 2 &&
         VectorPH->getPredecessors()[0] == EpilogueCheck &&
         "vector preheader must be entered from the epilogue check first");
  // Returns the value to resume at for \p ResumeForEpi: a phi in the vector
  // preheader merging the value computed by the main vector loop with the
  // value used when the main vector loop has been bypassed, or the former if
  // both are equal.
  auto GetResumeValue = [&](VPInstruction *ResumeForEpi,
                            const Twine &Name) -> VPValue * {
    VPValue *MainV = Plan.getOrAddLiveIn(ResumeForEpi->getUnderlyingValue());
    VPValue *BypassV =
        Plan.getOrAddLiveIn(ResumeForEpi->getOperand(1)->getUnderlyingValue());
    if (MainV == BypassV)
      return MainV;
    return VPBuilder(VectorPH->getFirstNonPhi())
        .createScalarPhi({MainV, BypassV}, {}, Name);
  };

  VPValue *IV = VectorLoop->getCanonicalIV();
  // When vectorizing the epilogue loop, the canonical induction needs to start
  // at the resume value from the main vector loop. Find the resume value
  // created during execution of the main VPlan. Add this resume value as an
  // offset to the canonical IV of the epilogue loop.
  VPValue *VPV = GetResumeValue(Markers.VectorTC, "vec.epilog.resume.val");
  assert(all_of(IV->users(),
                [](const VPUser *U) {
                  if (isa<VPScalarIVStepsRecipe, VPDerivedIVRecipe>(U))
                    return true;
                  auto *VPI = dyn_cast<VPInstruction>(U);
                  if (!VPI)
                    return false;
                  // Only users linear in the canonical IV (e.g. scaling it by
                  // a stride) stay correct when offsetting it below; others,
                  // like header masks, may need an epilogue-relative IV.
                  // The active-lane-masks and last active lane of a
                  // tail-folded epilogue use the full trip count, so they
                  // expect the offset IV, like the active-lane-mask phi's
                  // entry value.
                  unsigned Opc = VPI->getOpcode();
                  return Instruction::isCast(Opc) ||
                         is_contained({Instruction::Add, Instruction::Sub,
                                       Instruction::Mul, Instruction::Shl},
                                      Opc) ||
                         Opc == VPInstruction::WideActiveLaneMask;
                }) &&
         "the canonical IV should only be used by its increment, casts, "
         "stride scaling, ScalarIVSteps or DerivedIV when resetting the start "
         "value");
  VPBuilder Builder(Header->getFirstNonPhi());
  VPInstruction *Add = Builder.createAdd(IV, VPV);
  // Replace all users of the canonical IV and its increment with the offset
  // version, except for the Add itself and the canonical IV increment.
  auto *Increment = vputils::findCanonicalIVIncrement(Plan);
  assert(Increment && "Must have a canonical IV increment at this point");
  IV->replaceUsesWithIf(
      Add, [Add, Increment](VPUser *U) { return U != Add && U != Increment; });
  VPInstruction *OffsetIVInc =
      VPBuilder::getToInsertAfter(Increment).createAdd(Increment, VPV);
  Increment->replaceAllUsesWith(OffsetIVInc);
  OffsetIVInc->setOperand(0, Increment);

  // Resume values must be created in the vector preheader.
  VPBuilder PHBuilder(VectorPH->getFirstNonPhi());

  // Ensure that the start values for all header phi recipes are updated before
  // vectorizing the epilogue loop.
  for (VPRecipeBase &R : Header->phis()) {
    VPValue *ResumeVPV = nullptr;
    // TODO: Move setting of resume values to prepareToExecute.
    if (auto *ReductionPhi = dyn_cast<VPReductionPHIRecipe>(&R)) {
      // Find the reduction result by searching users of the phi's backedge
      // value.
      using namespace VPlanPatternMatch;
      auto *RdxResult = vputils::findUserRecursively<VPInstruction>(
          ReductionPhi->getBackedgeValue(),
          match_fn(m_VPInstruction<VPInstruction::ComputeReductionResult>()));
      assert(RdxResult && "expected to find reduction result");

      VPInstruction *ResumeForEpi = IRPhiToResumeForEpi.at(
          cast<PHINode>(ReductionPhi->getUnderlyingInstr()));

      // Check for FindIV pattern by looking for icmp user of RdxResult.
      // The pattern is: select(icmp ne RdxResult, Sentinel), RdxResult, Start
      VPValue *SentinelVPV = nullptr;
      bool IsFindIV = any_of(RdxResult->users(), [&](VPUser *U) {
        return match(U, VPlanPatternMatch::m_SpecificICmp(
                            ICmpInst::ICMP_NE, m_Specific(RdxResult),
                            m_VPValue(SentinelVPV)));
      });

      RecurKind RK = ReductionPhi->getRecurrenceKind();
      ResumeVPV = GetResumeValue(ResumeForEpi, "bc.merge.rdx");
      if (RecurrenceDescriptor::isAnyOfRecurrenceKind(RK) || IsFindIV) {
        VPValue *BypassOp = ResumeForEpi->getOperand(1);
        assert((isa<VPIRValue>(BypassOp) ||
                VPlanPatternMatch::match(
                    BypassOp,
                    m_VPInstruction<Instruction::Freeze>(m_VPValue()))) &&
               "expected live-in or Freeze");
        VPValue *StartV = Plan.getOrAddLiveIn(BypassOp->getUnderlyingValue());
        if (RecurrenceDescriptor::isAnyOfRecurrenceKind(RK)) {
          // VPReductionPHIRecipes for AnyOf reductions expect a boolean as
          // start value; compare the final value from the main vector loop
          // to the start value.
          ResumeVPV = PHBuilder.createICmp(CmpInst::ICMP_NE, ResumeVPV, StartV);
        } else {
          assert(isa<VPIRValue>(SentinelVPV) &&
                 "sentinel must be a live-in to be used in the preheader");
          // Use the start value frozen for the main plan, if any, when
          // computing the reduction result.
          if (match(BypassOp, m_Freeze(m_VPValue())))
            for (VPUser *U : RdxResult->users()) {
              if (match(U, m_FindIVResult(m_VPValue(), m_VPValue())))
                U->setOperand(2, StartV);
            }

          // Adjust resume: select(icmp eq ResumeVPV, StartV), Sentinel,
          // ResumeVPV
          VPValue *Cmp =
              PHBuilder.createICmp(CmpInst::ICMP_EQ, ResumeVPV, StartV);
          ResumeVPV = PHBuilder.createSelect(Cmp, SentinelVPV, ResumeVPV);
        }
        // TODO: materializeBroadcasts does not cover values in the vector
        // preheader.
        ReductionPhi->setStartValue(
            PHBuilder.createNaryOp(VPInstruction::Broadcast, ResumeVPV));
        continue;
      }
      if (auto *VPI = dyn_cast<VPInstruction>(ReductionPhi->getStartValue())) {
        assert(VPI->getOpcode() == VPInstruction::ReductionStartVector &&
               "unexpected start value");
        // Partial sub-reductions always start at 0 and account for the
        // reduction start value in a final subtraction. Update it to use the
        // resume value from the main vector loop.
        if (ReductionPhi->getVFScaleFactor() > 1 &&
            RecurrenceDescriptor::isSubRecurrenceKind(RK)) {
          auto *Sub = cast<VPInstruction>(RdxResult->getSingleUser());
          assert((Sub->getOpcode() == Instruction::Sub ||
                  Sub->getOpcode() == Instruction::FSub) &&
                 "Unexpected opcode");
          assert(isa<VPIRValue>(Sub->getOperand(0)) &&
                 "Expected operand to match the original start value of the "
                 "reduction");
          // For integer sub-reductions, verify start value is zero.
          // For FP sub-reductions, verify start value is negative zero.
          [[maybe_unused]] auto StartValueIsIdentity = [&] {
            Value *IdentityValue =
                getRecurrenceIdentity(RK, ResumeVPV->getScalarType(),
                                      ReductionPhi->getFastMathFlagsOrNone());
            auto *StartValue = dyn_cast<VPIRValue>(VPI->getOperand(0));
            return StartValue && StartValue->getValue() == IdentityValue;
          };
          assert(StartValueIsIdentity() &&
                 "Expected start value for partial sub-reduction to be zero "
                 "(or negative zero)");

          Sub->setOperand(0, ResumeVPV);
        } else {
          // The start vector may be shared by multiple reductions, so create
          // a new one using the resume.
          auto *NewStart = cast<VPInstruction>(VPI->clone());
          NewStart->setOperand(0, ResumeVPV);
          NewStart->insertBefore(VPI);
          ReductionPhi->setStartValue(NewStart);
        }
        continue;
      }
    } else if (isa<VPActiveLaneMaskPHIRecipe>(&R)) {
      // The active-lane-mask phi's entry value was computed assuming the
      // epilogue vector loop starts at 0. Rebuild it using the resume value
      // instead, so the mask reflects how many elements the main vector loop
      // already processed.
      VPBuilder EntryBuilder(Plan.getVectorPreheader());
      auto *EntryALM = EntryBuilder.createNaryOp(
          VPInstruction::ActiveLaneMask, {VPV, Plan.getTripCount()},
          R.getDebugLoc(), "active.lane.mask.entry");
      cast<VPHeaderPHIRecipe>(&R)->setStartValue(EntryALM);
      continue;
    } else {
      // Retrieve the induction resume value via ResumeForEpilogue.
      PHINode *IndPhi =
          isa<VPWidenInductionRecipe>(&R)
              ? cast<VPWidenInductionRecipe>(&R)->getPHINode()
              : cast<VPConditionalInductionPHIRecipe>(&R)->getPHINode();
      ResumeVPV =
          GetResumeValue(IRPhiToResumeForEpi.at(IndPhi), "bc.resume.val");
      auto *IntOrFpIV = dyn_cast<VPWidenIntOrFpInductionRecipe>(&R);
      if (IntOrFpIV && IntOrFpIV->isTruncated()) {
        // The resume value is for the original induction. Preserve any offset
        // folded into the truncated induction's start.
        // TODO: This is a short-term solution, as it relies on the induction
        // descriptor's IR start value. Compute the resume value with
        // createDerivedIV from the recipe's start and step instead.
        VPValue *OrigStart = Plan.getOrAddLiveIn(
            IntOrFpIV->getInductionDescriptor().getStartValue());
        VPValue *NarrowStart = IntOrFpIV->getStartValue();
        if (NarrowStart != OrigStart) {
          VPBuilder OffsetBuilder(VectorPH);
          VPValue *Offset = OffsetBuilder.createSub(NarrowStart, OrigStart);
          ResumeVPV = OffsetBuilder.createAdd(ResumeVPV, Offset);
        }
      }
    }
    assert(ResumeVPV && "Must have a resume value");
    cast<VPHeaderPHIRecipe>(&R)->setStartValue(ResumeVPV);
  }

  // Re-use the SCEVs expanded for the main loop instead of expanding them
  // again, which also lets simplifyLiveInsWithSCEV fold their users.
  // Others are expanded with the epilogue plan.
  // TODO: Remove once the epilogue plan uses the main plan's VPValues directly.
  for (VPExpandSCEVRecipe &ExpandR : make_early_inc_range(
           make_isa_range<VPExpandSCEVRecipe>(*Plan.getEntry()))) {
    Value *V = ExpandedSCEVs.lookup(ExpandR.getSCEV());
    if (!V)
      continue;
    VPValue *ExpandedVal = Plan.getOrAddLiveIn(V);
    ExpandR.replaceAllUsesWith(ExpandedVal);
    if (Plan.getTripCount() == &ExpandR)
      Plan.resetTripCount(ExpandedVal);
    ExpandR.eraseFromParent();
  }

  auto VScale = Config.getVScaleForTuning();
  unsigned MainLoopStep = estimateElementCount(MainLoopVF * MainLoopUF, VScale);
  unsigned EpilogueLoopStep = estimateElementCount(EpilogueVF, VScale);
  RUN_VPLAN_PASS(VPlanTransforms::addMinimumVectorEpilogueIterationCheck, Plan,
                 Plan.getOrAddLiveIn(Markers.VectorTC->getUnderlyingValue()),
                 Plan.requiresScalarEpilogue(), EpilogueVF, MainLoopStep,
                 EpilogueLoopStep, SE);
}

// Vectorize a byte scan whose only non-unit step consumes a particular
// adjacent pair. The matcher proves that each counter is an independent
// sum of single-byte and pair contributions.
namespace {

struct ByteScanCounter {
  PHINode *Phi;
  APInt Singles;
  bool Pair;
};

struct ByteScan {
  PHINode *Index;
  Value *Base;
  Value *Length;
  unsigned Trigger;
  unsigned Follower;
  SmallVector<ByteScanCounter, 12> Counters;
  std::array<Use *, 2> BaseUses;
  std::array<Use *, 2> LengthUses;
};

constexpr unsigned MaxByteScanBlocks = 24;
constexpr unsigned MaxByteScanCounters = 16;

struct ByteScanAffine {
  PHINode *Source;
  unsigned Delta;
};

struct ByteScanStep {
  SmallVector<ByteScanAffine, MaxByteScanCounters> Counters;
  unsigned Advance;
  bool ReadLookahead = false;
};

// Interpret one iteration up to the latch branch. Byte comparisons are
// concrete and recurrences are affine in the header PHIs. The only other
// symbolic condition is whether the guarded second byte is available.
class ByteScanProof {
  Loop &L;
  ByteScan &Scan;
  BasicBlock *Latch;
  LoadInst *Current;
  LoadInst *Lookahead;
  BinaryOperator *NextIndex;
  ICmpInst *LatchTest;
  ICmpInst *Guard = nullptr;
  ICmpInst *FollowerTest = nullptr;
  DenseMap<BasicBlock *, BasicBlock *> Path;

  std::optional<ByteScanAffine> affine(Value *V) {
    unsigned Delta = 0;
    // PHIs may chain through multiple merge blocks on the selected path.
    for (unsigned I = 0; I != 2 * MaxByteScanBlocks; ++I) {
      if (auto *Phi = dyn_cast<PHINode>(V)) {
        if (Phi->getParent() == L.getHeader())
          return ByteScanAffine{Phi, Delta};
        auto It = Path.find(Phi->getParent());
        if (It == Path.end())
          return std::nullopt;
        V = Phi->getIncomingValueForBlock(It->second);
      } else if (auto *Add = dyn_cast<BinaryOperator>(V)) {
        // preflight() has checked every addition and its constant operand.
        if (!L.contains(Add->getParent()) || ++Delta > 2)
          return std::nullopt;
        V = Add->getOperand(0);
      } else {
        return std::nullopt;
      }
    }
    return std::nullopt;
  }

public:
  ByteScanProof(Loop &L, ByteScan &Scan, BasicBlock *Latch, LoadInst *Current,
                LoadInst *Lookahead, BinaryOperator *NextIndex,
                ICmpInst *LatchTest)
      : L(L), Scan(Scan), Latch(Latch), Current(Current), Lookahead(Lookahead),
        NextIndex(NextIndex), LatchTest(LatchTest) {}

  bool preflight() {
    // Reject effects and unsupported computations even in CFG blocks no
    // concrete byte can reach. Bound the analysis independently of IR size.
    unsigned NumInstructions = 0;
    for (BasicBlock *Block : L.blocks()) {
      for (Instruction &I : *Block) {
        if (++NumInstructions > 128)
          return false;
        if (&I == Current || &I == Lookahead ||
            &I == Current->getPointerOperand() ||
            &I == Lookahead->getPointerOperand())
          continue;
        if (auto *Phi = dyn_cast<PHINode>(&I)) {
          if (Phi->getNumIncomingValues() > 64 ||
              (!I.getType()->isIntegerTy(32) && !I.getType()->isIntegerTy(64)))
            return false;
          continue;
        }
        if (auto *Add = dyn_cast<BinaryOperator>(&I)) {
          auto *One = dyn_cast<ConstantInt>(Add->getOperand(1));
          if (Add->getOpcode() != Instruction::Add || !One || !One->isOne() ||
              Add->hasNoSignedWrap() ||
              (!Add->getType()->isIntegerTy(64) &&
               (!Add->getType()->isIntegerTy(32) || Add->hasNoUnsignedWrap())))
            return false;
          continue;
        }
        if (auto *Cmp = dyn_cast<ICmpInst>(&I)) {
          if (Cmp->hasSameSign())
            return false;
          if (Cmp == LatchTest)
            continue;
          if (Cmp->getPredicate() == ICmpInst::ICMP_ULT &&
              Cmp->getOperand(0) == NextIndex &&
              Cmp->getOperand(1) == Scan.Length && !Guard) {
            Guard = Cmp;
            continue;
          }
          if (Cmp->getOperand(0) == Current &&
              isa<ConstantInt>(Cmp->getOperand(1)))
            continue;
          if (Cmp->getOperand(0) == Lookahead && Cmp->isEquality() &&
              !FollowerTest) {
            if (auto *Byte = dyn_cast<ConstantInt>(Cmp->getOperand(1))) {
              Scan.Follower = Byte->getZExtValue();
              FollowerTest = Cmp;
              continue;
            }
          }
          return false;
        }
        if (auto *Switch = dyn_cast<SwitchInst>(&I)) {
          if (Switch->getCondition() != Current || Switch->getNumCases() > 32)
            return false;
          continue;
        }
        if (!isa<CondBrInst, UncondBrInst>(&I))
          return false;
      }
    }
    return Guard && FollowerTest;
  }

  Use &getGuardLengthUse() const { return Guard->getOperandUse(1); }

  std::optional<ByteScanStep> step(unsigned Byte, bool HasNext,
                                   bool FollowerMatches) {
    ByteScanStep Step;
    Path.clear();
    BasicBlock *Block = L.getHeader();
    Path.insert({Block, L.getLoopPreheader()});

    while (true) {
      if (Block == Lookahead->getParent()) {
        if (!HasNext)
          return std::nullopt;
        Step.ReadLookahead = true;
      }
      if (Block == Latch)
        break;

      BasicBlock *Successor;
      if (auto *Switch = dyn_cast<SwitchInst>(Block->getTerminator())) {
        Successor = Switch->getDefaultDest();
        for (auto Case : Switch->cases())
          if (Case.getCaseValue()->equalsInt(Byte)) {
            Successor = Case.getCaseSuccessor();
            break;
          }
      } else if (auto *Br = dyn_cast<CondBrInst>(Block->getTerminator())) {
        auto *Cmp = dyn_cast<ICmpInst>(Br->getCondition());
        bool Cond;
        if (Cmp == Guard) {
          Cond = HasNext;
        } else if (Cmp == FollowerTest && Step.ReadLookahead) {
          Cond = FollowerMatches == (Cmp->getPredicate() == ICmpInst::ICMP_EQ);
        } else if (Cmp && L.contains(Cmp->getParent()) &&
                   Cmp->getOperand(0) == Current) {
          auto *C = cast<ConstantInt>(Cmp->getOperand(1));
          Cond = ICmpInst::compare(APInt(8, Byte), C->getValue(),
                                   Cmp->getPredicate());
        } else {
          return std::nullopt;
        }
        Successor = Br->getSuccessor(Cond ? 0 : 1);
      } else {
        Successor = cast<UncondBrInst>(Block->getTerminator())->getSuccessor(0);
      }
      if (!L.contains(Successor) || !Path.insert({Successor, Block}).second)
        return std::nullopt;
      Block = Successor;
    }

    auto Next = affine(Scan.Index->getIncomingValueForBlock(Latch));
    if (!Next || Next->Source != Scan.Index ||
        (Next->Delta != 1 && Next->Delta != 2))
      return std::nullopt;
    Step.Advance = Next->Delta;
    for (const ByteScanCounter &Counter : Scan.Counters) {
      auto Count = affine(Counter.Phi->getIncomingValueForBlock(Latch));
      if (!Count || Count->Delta > 1 || !Count->Source->getType()->isIntegerTy(32))
        return std::nullopt;
      Step.Counters.push_back(*Count);
    }
    return Step;
  }
};

static std::optional<ByteScan> matchByteScan(Loop &L) {
  BasicBlock *Header = L.getHeader();
  auto *Switch = dyn_cast<SwitchInst>(Header->getTerminator());
  if (!Switch || !Switch->getCondition()->getType()->isIntegerTy(8) ||
      L.getNumBlocks() > MaxByteScanBlocks || !L.getSubLoops().empty() ||
      !Header->hasNPredecessors(2))
    return std::nullopt;
  for (BasicBlock *Block : L.blocks())
    if (Block->getTerminator()->getNumSuccessors() > 33)
      return std::nullopt;
  if (!L.isLoopSimplifyForm())
    return std::nullopt;

  BasicBlock *Preheader = L.getLoopPreheader();
  BasicBlock *Latch = L.getLoopLatch();
  if (!Preheader || !isa<UncondBrInst>(Preheader->getTerminator()) || !Latch ||
      L.getExitingBlock() != Latch)
    return std::nullopt;
  auto *LatchBr = dyn_cast<CondBrInst>(Latch->getTerminator());
  if (!LatchBr || LatchBr->getSuccessor(0) != Header ||
      L.contains(LatchBr->getSuccessor(1)))
    return std::nullopt;
  auto *LatchTest = dyn_cast<ICmpInst>(LatchBr->getCondition());
  if (!LatchTest || LatchTest->getParent() != Latch ||
      LatchTest->getPredicate() != ICmpInst::ICMP_ULT)
    return std::nullopt;
  Value *Length = LatchTest->getOperand(1);
  if (!Length->getType()->isIntegerTy(64) || !L.isLoopInvariant(Length))
    return std::nullopt;

  // A loop without natural subloops can still contain an irreducible cycle.
  // Verify the whole region is acyclic after cutting the latch backedge.
  SmallPtrSet<BasicBlock *, MaxByteScanBlocks> Finished, Active;
  auto IsAcyclic = [&](auto &&Visit, BasicBlock *Block) -> bool {
    if (Finished.contains(Block))
      return true;
    if (!Active.insert(Block).second)
      return false;
    if (Block != Latch)
      for (BasicBlock *Succ : successors(Block))
        if (!L.contains(Succ) || !Visit(Visit, Succ))
          return false;
    Active.erase(Block);
    Finished.insert(Block);
    return true;
  };
  if (!IsAcyclic(IsAcyclic, Header) || Finished.size() != L.getNumBlocks())
    return std::nullopt;

  const DataLayout &DL = Header->getDataLayout();
  if (DL.getPointerSizeInBits(0) != 64 || DL.getIndexSizeInBits(0) != 64 ||
      DL.isNonIntegralAddressSpace(0))
    return std::nullopt;
  auto GetByteGEP = [](LoadInst *Load) -> GetElementPtrInst * {
    if (!Load || !Load->isSimple() || !Load->getType()->isIntegerTy(8) ||
        Load->getPointerAddressSpace() != 0)
      return nullptr;
    auto *GEP = dyn_cast<GetElementPtrInst>(Load->getPointerOperand());
    if (!GEP || !GEP->isInBounds() || GEP->getNumIndices() != 1 ||
        !GEP->getSourceElementType()->isIntegerTy(8))
      return nullptr;
    return GEP;
  };

  auto *Current = dyn_cast<LoadInst>(Switch->getCondition());
  auto *CurrentGEP = GetByteGEP(Current);
  if (!CurrentGEP || Current->getParent() != Header ||
      CurrentGEP->getParent() != Header)
    return std::nullopt;
  auto *Index = dyn_cast<PHINode>(CurrentGEP->getOperand(1));
  Value *Base = CurrentGEP->getPointerOperand();
  if (!Index || Index->getParent() != Header ||
      !Index->getType()->isIntegerTy(64) || !L.isLoopInvariant(Base) ||
      LatchTest->getOperand(0) != Index->getIncomingValueForBlock(Latch))
    return std::nullopt;

  ByteScan Scan{Index, Base, Length, 0, 0, {}, {}, {}};
  for (PHINode &Phi : Header->phis()) {
    auto *Seed = dyn_cast<ConstantInt>(Phi.getIncomingValueForBlock(Preheader));
    if (!Seed || !Seed->isZero())
      return std::nullopt;
    if (&Phi == Index)
      continue;
    if (!Phi.getType()->isIntegerTy(32) ||
        Scan.Counters.size() == MaxByteScanCounters)
      return std::nullopt;
    Scan.Counters.push_back({&Phi, APInt(256, 0), false});
  }
  if (Scan.Counters.empty())
    return std::nullopt;

  LoadInst *Lookahead = nullptr;
  GetElementPtrInst *LookaheadGEP = nullptr;
  BinaryOperator *NextIndex = nullptr;
  // Any extra load must also be a byte load, from the same base at Index + 1.
  unsigned NumInstructions = 0;
  for (BasicBlock *Block : L.blocks()) {
    for (Instruction &I : *Block) {
      if (++NumInstructions > 128)
        return std::nullopt;
      auto *Load = dyn_cast<LoadInst>(&I);
      if (!Load || Load == Current)
        continue;
      auto *GEP = GetByteGEP(Load);
      if (Lookahead || !GEP || !L.contains(GEP->getParent()) ||
          GEP->getPointerOperand() != Base)
        return std::nullopt;
      NextIndex = dyn_cast<BinaryOperator>(GEP->getOperand(1));
      if (!NextIndex || !L.contains(NextIndex->getParent()) ||
          NextIndex->getOpcode() != Instruction::Add ||
          NextIndex->getOperand(0) != Index)
        return std::nullopt;
      Lookahead = Load;
      LookaheadGEP = GEP;
    }
  }
  if (!Lookahead)
    return std::nullopt;

  ByteScanProof Proof(L, Scan, Latch, Current, Lookahead, NextIndex, LatchTest);
  if (!Proof.preflight())
    return std::nullopt;

  DenseMap<PHINode *, unsigned> CounterNumbers;
  for (auto [I, Counter] : enumerate(Scan.Counters))
    CounterNumbers.try_emplace(Counter.Phi, I);

  // A duplicated PHI may take its new value from another PHI whenever their
  // transition signatures and zero seeds agree. This is an inductive equality
  // even across wraparound.
  SmallVector<unsigned, MaxByteScanCounters> Dependencies(Scan.Counters.size(),
                                                          0);
  auto Record = [&](const ByteScanStep &Step, unsigned Byte, bool Pair) {
    for (auto [I, Count] : enumerate(Step.Counters)) {
      auto Source = CounterNumbers.find(Count.Source);
      if (Source == CounterNumbers.end())
        return false;
      Dependencies[I] |= 1u << Source->second;
      ByteScanCounter &Counter = Scan.Counters[I];
      if (Pair)
        Counter.Pair = Count.Delta == 1;
      else if (Count.Delta == 1)
        Counter.Singles.setBit(Byte);
    }
    return true;
  };

  bool FoundTrigger = false;
  for (unsigned Byte = 0; Byte != 256; ++Byte) {
    auto Alone = Proof.step(Byte, false, false);
    auto Followed = Proof.step(Byte, true, false);
    if (!Alone || !Followed || Alone->Advance != 1 || Followed->Advance != 1)
      return std::nullopt;
    for (auto [I, Count] : enumerate(Followed->Counters))
      if (Count.Delta != Alone->Counters[I].Delta)
        return std::nullopt;
    // Record both sets of dependencies in case the increments are equal, but
    // the paths copy different recurrences.
    if (!Record(*Alone, Byte, false) || !Record(*Followed, Byte, false))
      return std::nullopt;
    if (!Followed->ReadLookahead)
      continue;
    if (FoundTrigger || Byte == Scan.Follower)
      return std::nullopt;
    auto Pair = Proof.step(Byte, true, true);
    if (!Pair || !Pair->ReadLookahead || Pair->Advance != 2 ||
        !Record(*Pair, Byte, true))
      return std::nullopt;
    Scan.Trigger = Byte;
    FoundTrigger = true;
  }
  if (!FoundTrigger)
    return std::nullopt;

  for (auto [I, Counter] : enumerate(Scan.Counters))
    for (auto [J, Source] : enumerate(Scan.Counters))
      if ((Dependencies[I] & (1u << J)) &&
          (Counter.Singles != Source.Singles || Counter.Pair != Source.Pair))
        return std::nullopt;
  Scan.BaseUses = {&CurrentGEP->getOperandUse(0),
                   &LookaheadGEP->getOperandUse(0)};
  Scan.LengthUses = {&Proof.getGuardLengthUse(), &LatchTest->getOperandUse(1)};
  return Scan;
}

constexpr unsigned ByteScanWidth = 32;

struct ByteScanRange {
  unsigned Begin;
  unsigned End;

  unsigned cost() const {
    return End == Begin + 1 || Begin == 0 || End == 256 ? 1 : 2;
  }
};

static SmallVector<ByteScanRange, 8> getByteScanRanges(APInt Bytes) {
  SmallVector<ByteScanRange, 8> Ranges;
  while (!Bytes.isZero()) {
    unsigned Begin = Bytes.countr_zero();
    unsigned End = Begin + Bytes.lshr(Begin).countr_one();
    Ranges.push_back({Begin, End});
    Bytes.clearBits(Begin, End);
  }
  return Ranges;
}

static unsigned getByteScanRangeCost(ArrayRef<ByteScanRange> Ranges) {
  unsigned Cost = 0;
  for (const ByteScanRange &Range : Ranges)
    Cost += Range.cost() + 1;
  return Cost;
}

struct ByteScanClass {
  APInt Bytes;
  SmallVector<ByteScanRange, 8> Ranges;
  SmallVector<unsigned, 4> Sum;
  bool Invert = false;
  bool ReusesPairMask = false;
};

static SmallVector<ByteScanClass, 8>
planByteScanClasses(const ByteScan &Scan,
                    std::optional<unsigned> ExtraByte = std::nullopt) {
  SmallVector<APInt, 8> Classes;
  for (const ByteScanCounter &Counter : Scan.Counters)
    if (!is_contained(Classes, Counter.Singles))
      Classes.push_back(Counter.Singles);
  llvm::stable_sort(Classes, [](const APInt &A, const APInt &B) {
    return A.popcount() < B.popcount();
  });

  SmallVector<ByteScanClass, 8> Plan;
  if (ExtraByte) {
    APInt Singleton = APInt::getOneBitSet(256, *ExtraByte);
    if (is_contained(Classes, Singleton))
      return {};
    Plan.push_back({Singleton, {{*ExtraByte, *ExtraByte + 1}}, {}, false, true});
  }
  bool UsesExtraByte = false;
  for (const APInt &Bytes : Classes) {
    auto Ranges = getByteScanRanges(Bytes);
    auto Complement = getByteScanRanges(~Bytes);
    bool Invert =
        getByteScanRangeCost(Complement) < getByteScanRangeCost(Ranges);
    ByteScanClass &Class = Plan.emplace_back(ByteScanClass{
        Bytes, Invert ? std::move(Complement) : std::move(Ranges), {}, Invert});

    // If earlier classes partition the complement, compute the class count
    // using their totals outside the vector loop. Try the largest sets first.
    APInt Remaining = ~Bytes;
    for (unsigned I = Plan.size() - 1; I != 0 && !Remaining.isZero(); --I) {
      const ByteScanClass &Candidate = Plan[I - 1];
      // Prefer all existing totals. The optional singleton is only useful
      // when it avoids materializing a class with several ranges.
      if (Candidate.ReusesPairMask && Class.Ranges.size() < 2)
        break;
      const APInt &Part = Candidate.Bytes;
      if (Part.isZero() || (Part & Remaining) != Part)
        continue;
      Class.Sum.push_back(I - 1);
      Remaining ^= Part;
    }
    if (Remaining.isZero()) {
      UsesExtraByte |= ExtraByte && is_contained(Class.Sum, 0u);
      Class.Ranges.clear();
      Class.Invert = true;
    } else {
      Class.Sum.clear();
    }
  }
  if (ExtraByte && !UsesExtraByte)
    return {};
  return Plan;
}

static bool canLowerByteScan(LLVMContext &Ctx, const TargetTransformInfo &TTI,
                             ArrayRef<ByteScanClass> Classes) {
  auto *Word = Type::getInt32Ty(Ctx);
  auto *Bytes = FixedVectorType::get(Type::getInt8Ty(Ctx), ByteScanWidth);
  auto *Mask = FixedVectorType::get(Type::getInt1Ty(Ctx), ByteScanWidth);
  constexpr auto Kind = TTI::TCK_RecipThroughput;
  InstructionCost Load =
      TTI.getMemoryOpCost(Instruction::Load, Bytes, Align(1), 0, Kind);
  InstructionCost Add =
      TTI.getArithmeticInstrCost(Instruction::Add, Word, Kind);
  InstructionCost Popcount =
      TTI.getIntrinsicInstrCost({Intrinsic::ctpop, Word, {Word}}, Kind);
  InstructionCost MaskCast =
      TTI.getCastInstrCost(Instruction::BitCast, Word, Mask,
                           TTI::CastContextHint::None, Kind);
  if (!Load.isValid() || !Add.isValid() || !Popcount.isValid() ||
      !MaskCast.isValid() || Popcount > Add || MaskCast > Add)
    return false;

  // Budget for induction, the adjacent-pair mask, and the comparisons and
  // population counts used to update the individual byte classes.
  InstructionCost Cost = Load + 2 * MaskCast + Popcount + Add + 7;
  for (const ByteScanClass &Class : Classes)
    if (!Class.Ranges.empty()) {
      Cost += Popcount + Add;
      if (!Class.ReusesPairMask)
        Cost += getByteScanRangeCost(Class.Ranges) + MaskCast;
    }
  return Cost <= ByteScanWidth + ByteScanWidth / 2;
}

static SmallVector<ByteScanClass, 8>
selectByteScanClasses(const ByteScan &Scan, LLVMContext &Ctx,
                      const TargetTransformInfo &TTI) {
  auto Classes = planByteScanClasses(Scan);
  if (canLowerByteScan(Ctx, TTI, Classes))
    return Classes;

  // Preserve the standard plan when it is already profitable. Otherwise
  // try a singleton total using one of the pair masks we already compute.
  for (unsigned Byte : {Scan.Trigger, Scan.Follower}) {
    Classes = planByteScanClasses(Scan, Byte);
    if (!Classes.empty() && canLowerByteScan(Ctx, TTI, Classes))
      return Classes;
  }
  return {};
}

// Padding may only add lanes that contribute to no materialized mask.
static std::optional<unsigned>
getByteScanPadding(const ByteScan &Scan, ArrayRef<ByteScanClass> Classes) {
  APInt Used(256, 0);
  Used.setBit(Scan.Trigger);
  Used.setBit(Scan.Follower);
  for (const ByteScanClass &Class : Classes)
    if (!Class.Ranges.empty())
      Used |= Class.Invert ? ~Class.Bytes : Class.Bytes;
  if (Used.isAllOnes())
    return std::nullopt;
  return Used.countr_one();
}

static void lowerByteScan(const ByteScan &Scan, Loop &ScalarLoop, LoopInfo &LI,
                          DominatorTree &DT, ScalarEvolution &SE,
                          ArrayRef<ByteScanClass> Classes,
                          const VectorizeOptions &Opts,
                          OptimizationRemarkEmitter &ORE) {
  BasicBlock *Check = ScalarLoop.getLoopPreheader();
  BasicBlock *ScalarHeader = ScalarLoop.getHeader();
  Function *F = Check->getParent();
  DebugLoc Loc = ScalarLoop.getStartLoc();
  MDNode *OrigLoopID = ScalarLoop.getLoopID();

  SE.forgetTopmostLoop(&ScalarLoop);
  SE.forgetBlockAndLoopDispositions();
  BasicBlock *ScalarPH =
      SplitBlock(Check, Check->getTerminator(), &DT, &LI, nullptr,
                 "byte.scan.scalar.ph");
  auto NewBlock = [&](StringRef Name) {
    return BasicBlock::Create(F->getContext(), Name, F, ScalarPH);
  };
  BasicBlock *VectorPH = NewBlock("byte.scan.vector.ph");
  BasicBlock *Body = NewBlock("byte.scan.vector.body");
  BasicBlock *Exit = NewBlock("byte.scan.vector.exit");
  BasicBlock *Entry = VectorPH;
  BasicBlock *Latch = Body;
  SmallVector<BasicBlock *, 8> ParentBlocks{VectorPH, Exit};
  SmallVector<BasicBlock *, 2> VectorBlocks{Body};

  Instruction *OldBranch = Check->getTerminator();
  IRBuilder<> B(OldBranch);
  B.SetCurrentDebugLocation(Loc);
  // The first scalar iteration unconditionally loads through Base at index
  // zero and reaches the latch branch on Length. Poison at either use, or
  // dereferencing an undef pointer, is UB. Fix any undef choices for the
  // bounds checks and both loops, keeping the existing widened load guards.
  auto FreezeInvariant = [&](Value *V, ArrayRef<Use *> Uses, StringRef Name) {
    if (isGuaranteedNotToBeUndefOrPoison(V, nullptr, OldBranch, &DT))
      return V;
    Value *Frozen = B.CreateFreeze(V, Name);
    for (Use *U : Uses)
      U->set(Frozen);
    return Frozen;
  };
  Value *Base = FreezeInvariant(Scan.Base, Scan.BaseUses, "byte.scan.base");
  Value *Length =
      FreezeInvariant(Scan.Length, Scan.LengthUses, "byte.scan.length");

  auto *Zero = B.getInt32(0);
  auto *IndexZero = B.getInt64(0);
  auto *VecTy = FixedVectorType::get(B.getInt8Ty(), ByteScanWidth);

  std::optional<unsigned> Padding = getByteScanPadding(Scan, Classes);
  Value *SeedIndex = IndexZero;
  PHINode *SeedBytes = nullptr;
  if (Padding) {
    Entry = NewBlock("byte.scan.vector.entry");
    BasicBlock *Partial = NewBlock("byte.scan.vector.partial");
    BasicBlock *LoadFull = NewBlock("byte.scan.vector.load.full");
    BasicBlock *LoadEight = NewBlock("byte.scan.vector.load.eight");
    BasicBlock *LoadSixteen = NewBlock("byte.scan.vector.load.sixteen");
    Latch = NewBlock("byte.scan.vector.latch");
    ParentBlocks.append({Entry, Partial, LoadFull, LoadEight, LoadSixteen});
    VectorBlocks.push_back(Latch);

    B.SetInsertPoint(VectorPH);
    SeedBytes = B.CreatePHI(VecTy, 3, "byte.scan.first.bytes");
    auto *Seed = B.CreatePHI(B.getInt64Ty(), 3, "byte.scan.first.index");
    SeedIndex = Seed;

    B.SetInsertPoint(Entry);
    B.CreateCondBr(B.CreateICmpUGT(Length, B.getInt64(ByteScanWidth)),
                   LoadFull, Partial);
    B.SetInsertPoint(Partial);
    B.CreateCondBr(B.CreateICmpUGT(Length, B.getInt64(16)), LoadSixteen,
                   LoadEight);
    B.SetInsertPoint(LoadFull);
    SeedBytes->addIncoming(B.CreateAlignedLoad(VecTy, Base, Align(1)),
                           LoadFull);
    Seed->addIncoming(IndexZero, LoadFull);
    B.CreateBr(VectorPH);

    // Put the actual bytes in the upper lanes so the last trigger is always
    // bit 31. A biased initial index advances to the actual processed length
    // on the first iteration. Only an in-bounds full entry takes the latch.
    for (auto [Load, Width] :
         {std::pair{LoadEight, 8u}, std::pair{LoadSixteen, 16u}}) {
      B.SetInsertPoint(Load);
      auto *Ty = FixedVectorType::get(B.getInt8Ty(), Width);
      Value *Bytes = B.CreateAlignedLoad(Ty, Base, Align(1));
      Constant *Fill =
          ConstantVector::getSplat(ElementCount::getFixed(Width),
                                   B.getInt8(*Padding));
      SmallVector<int, ByteScanWidth> Shuffle(ByteScanWidth - Width, 0);
      for (unsigned I = 0; I != Width; ++I)
        Shuffle.push_back(Width + I);
      SeedBytes->addIncoming(B.CreateShuffleVector(Fill, Bytes, Shuffle),
                             Load);
      Seed->addIncoming(B.getInt64(uint64_t(Width) - ByteScanWidth), Load);
      B.CreateBr(VectorPH);
    }
  }

  B.SetInsertPoint(OldBranch);
  // Use the signed comparison to keep widened accesses on the nonnegative
  // side of the pointer's signed index range.
  Value *Vectorize = B.CreateICmpSGT(
      Length, B.getInt64(Padding ? 8 : ByteScanWidth));
  B.CreateCondBr(Vectorize, Entry, ScalarPH);
  OldBranch->eraseFromParent();

  B.SetInsertPoint(VectorPH);
  B.CreateBr(Body);

  B.SetInsertPoint(Body);
  auto *Index = B.CreatePHI(B.getInt64Ty(), 2, "byte.scan.index");
  Index->addIncoming(SeedIndex, VectorPH);
  auto *Carry = B.CreatePHI(B.getInt32Ty(), 2, "byte.scan.carry");
  Carry->addIncoming(Zero, VectorPH);
  auto *Pairs = B.CreatePHI(B.getInt32Ty(), 2, "byte.scan.pairs");
  Pairs->addIncoming(Zero, VectorPH);
  SmallVector<PHINode *, 8> Counts(Classes.size());
  for (auto [I, Class] : enumerate(Classes)) {
    if (Class.Ranges.empty())
      continue;
    Counts[I] = B.CreatePHI(B.getInt32Ty(), 2, "byte.scan.count");
    Counts[I]->addIncoming(Zero, VectorPH);
  }

  PHINode *BytePhi = nullptr;
  Value *Loaded;
  if (SeedBytes) {
    BytePhi = B.CreatePHI(VecTy, 2, "byte.scan.loaded");
    BytePhi->addIncoming(SeedBytes, VectorPH);
    Loaded = BytePhi;
  } else {
    Value *Address = B.CreateGEP(B.getInt8Ty(), Base, Index);
    Loaded = B.CreateAlignedLoad(VecTy, Address, Align(1));
  }
  Value *Bytes = B.CreateFreeze(Loaded, "byte.scan.bytes");
  auto Splat = [&](unsigned C) {
    return ConstantVector::getSplat(ElementCount::getFixed(ByteScanWidth),
                                    B.getInt8(C));
  };
  DenseMap<std::pair<unsigned, unsigned>, Value *> Masks;
  auto GetRangeMask = [&](const ByteScanRange &Range) -> Value * {
    Value *&Mask = Masks[{Range.Begin, Range.End}];
    if (Mask)
      return Mask;
    if (Range.End == Range.Begin + 1)
      Mask = B.CreateICmpEQ(Bytes, Splat(Range.Begin));
    else if (Range.Begin == 0)
      Mask = B.CreateICmpULT(Bytes, Splat(Range.End));
    else if (Range.End == 256)
      Mask = B.CreateICmpUGE(Bytes, Splat(Range.Begin));
    else
      Mask = B.CreateICmpULT(B.CreateAdd(Bytes, Splat(-Range.Begin)),
                             Splat(Range.End - Range.Begin));
    return Mask;
  };
  DenseMap<Value *, Value *> ScalarMasks;
  auto GetMaskBits = [&](Value *Mask) {
    Value *&Bits = ScalarMasks[Mask];
    if (!Bits)
      Bits = B.CreateBitCast(Mask, B.getInt32Ty());
    return Bits;
  };
  auto CountBits = [&](Value *Bits) {
    return B.CreateUnaryIntrinsic(Intrinsic::ctpop, Bits);
  };

  Value *Triggers = GetMaskBits(GetRangeMask({Scan.Trigger, Scan.Trigger + 1}));
  Value *Followers =
      GetMaskBits(GetRangeMask({Scan.Follower, Scan.Follower + 1}));
  Value *NextCarry = B.CreateLShr(Triggers, ByteScanWidth - 1, "byte.scan.last");
  // A trigger cannot be a follower, so matching pairs are disjoint. Shift
  // the trigger mask by one to count each pair in its follower's block.
  Value *PairMask =
      B.CreateAnd(B.CreateOr(B.CreateShl(Triggers, 1), Carry), Followers);
  Value *NextPairs = B.CreateAdd(Pairs, CountBits(PairMask));
  Carry->addIncoming(NextCarry, Latch);
  Pairs->addIncoming(NextPairs, Latch);

  SmallVector<Value *, 8> PartialCounts(Classes.size());
  for (auto [I, Class] : enumerate(Classes)) {
    if (!Counts[I])
      continue;
    Value *Mask = nullptr;
    for (const ByteScanRange &Range : Class.Ranges) {
      Value *Part = GetRangeMask(Range);
      Mask = Mask ? B.CreateOr(Mask, Part) : Part;
    }
    PartialCounts[I] = B.CreateAdd(Counts[I], CountBits(GetMaskBits(Mask)));
    Counts[I]->addIncoming(PartialCounts[I], Latch);
  }
  Value *NextIndex = B.CreateAdd(Index, B.getInt64(ByteScanWidth));
  Index->addIncoming(NextIndex, Latch);
  Value *AfterNextBlock = B.CreateAdd(NextIndex, B.getInt64(ByteScanWidth));
  B.CreateCondBr(B.CreateICmpULT(AfterNextBlock, Length), Latch, Exit);
  if (BytePhi) {
    B.SetInsertPoint(Latch);
    Value *Address = B.CreateGEP(B.getInt8Ty(), Base, NextIndex);
    BytePhi->addIncoming(B.CreateAlignedLoad(VecTy, Address, Align(1)), Latch);
    B.CreateBr(Body);
  }

  // Always leave a scalar iteration, and replay the last vector byte if
  // it was a trigger. The scalar loop decides whether to consume its follower.
  B.SetInsertPoint(Exit);
  auto Close = [&](Value *V) -> Value * {
    auto *LCSSA = B.CreatePHI(V->getType(), 1, V->getName() + ".lcssa");
    LCSSA->addIncoming(V, Body);
    return LCSSA;
  };
  Value *FinalCarry = Close(NextCarry);
  Value *FinalPairs = Close(NextPairs);
  SmallVector<Value *, 8> Totals;
  for (Value *Partial : PartialCounts)
    Totals.push_back(Partial ? Close(Partial) : Zero);
  Value *FinalIndex = Close(NextIndex);
  Value *ResumeIndex =
      B.CreateSub(FinalIndex, B.CreateZExt(FinalCarry, B.getInt64Ty()));
  Value *VectorBytes = B.CreateTrunc(FinalIndex, B.getInt32Ty());
  for (auto [I, Class] : enumerate(Classes)) {
    for (unsigned Part : Class.Sum)
      Totals[I] = B.CreateAdd(Totals[I], Totals[Part]);
    if (Class.Invert)
      Totals[I] = B.CreateSub(VectorBytes, Totals[I]);
  }

  SmallVector<Value *, 16> AdjustedCounts(2 * Classes.size());
  SmallVector<Value *, 12> ResumeCounts;
  for (const ByteScanCounter &Counter : Scan.Counters) {
    auto Class = llvm::find_if(Classes, [&](const ByteScanClass &C) {
      return C.Bytes == Counter.Singles;
    });
    unsigned I = Class - Classes.begin();
    Value *&Total = AdjustedCounts[2 * I + Counter.Pair];
    if (!Total) {
      // Replace each pair's two single-byte contributions with its pair
      // contribution, then remove the last trigger if the scalar loop
      // will process it again.
      Total = Totals[I];
      bool CountsTrigger = Counter.Singles[Scan.Trigger];
      int Correction =
          int(Counter.Pair) - int(CountsTrigger) -
          int(Counter.Singles[Scan.Follower]);
      if (Correction > 0)
        Total = B.CreateAdd(Total, FinalPairs);
      else if (Correction < 0)
        Total = B.CreateSub(Total, Correction == -2
                                       ? B.CreateShl(FinalPairs, 1)
                                       : FinalPairs);
      if (CountsTrigger)
        Total = B.CreateSub(Total, FinalCarry);
    }
    ResumeCounts.push_back(Total);
  }
  B.CreateBr(ScalarPH);

  B.SetInsertPoint(&ScalarPH->front());
  auto Resume = [&](PHINode *Phi, Value *Total) {
    auto *Merge = B.CreatePHI(Phi->getType(), 2, "byte.scan.resume");
    Merge->addIncoming(Phi->getIncomingValueForBlock(ScalarPH), Check);
    Merge->addIncoming(Total, Exit);
    Phi->setIncomingValueForBlock(ScalarPH, Merge);
  };
  Resume(Scan.Index, ResumeIndex);
  for (auto [Counter, Total] : zip_equal(Scan.Counters, ResumeCounts))
    Resume(Counter.Phi, Total);

  auto *VectorLoop = LI.AllocateLoop();
  if (Loop *Parent = ScalarLoop.getParentLoop()) {
    Parent->addChildLoop(VectorLoop);
    for (BasicBlock *BB : ParentBlocks)
      Parent->addBasicBlockToLoop(BB, LI);
  } else {
    LI.addTopLevelLoop(VectorLoop);
  }
  for (BasicBlock *BB : VectorBlocks)
    VectorLoop->addBasicBlockToLoop(BB, LI);
  SmallVector<DominatorTree::UpdateType, 16> Updates = {
      {DominatorTree::Insert, Check, Entry}};
  for (BasicBlock *BB : concat<BasicBlock *>(ParentBlocks, VectorBlocks))
    for (BasicBlock *Succ : successors(BB))
      Updates.push_back({DominatorTree::Insert, BB, Succ});
  DT.applyUpdates(Updates);

  for (auto [NewLoop, Followup] :
       {std::pair{VectorLoop, "llvm.loop.vectorize.followup_vectorized"},
        std::pair{&ScalarLoop, "llvm.loop.vectorize.followup_epilogue"}}) {
    if (auto FollowupID = makeFollowupLoopID(
            OrigLoopID, {"llvm.loop.vectorize.followup_all", Followup})) {
      NewLoop->setLoopID(*FollowupID);
    } else {
      if (OrigLoopID)
        NewLoop->setLoopID(OrigLoopID);
      LoopVectorizeHints(Opts, NewLoop, false, ORE).setAlreadyVectorized();
      if (NewLoop == &ScalarLoop)
        addStringMetadataToLoop(
            NewLoop, StringRef("llvm.loop.unroll.runtime.disable"));
    }
  }

  ORE.emit([&] {
    return OptimizationRemark(LV_NAME, "VectorizedByteScan", Loc, ScalarHeader)
           << "vectorized adjacent-pair byte scan (vectorization width: "
           << ore::NV("VectorizationFactor", ByteScanWidth) << ")";
  });
}

} // namespace

namespace {

struct ByteSearch {
  PHINode *Position;
  LoadInst *Load;
  // A null base denotes pointer induction. Otherwise Position is a
  // pointer-sized index, and the latch may compare Position + Offset to Bound.
  Value *Base;
  Value *Bound;
  Value *Offset;
  APInt StopBytes;
  SmallVector<PHINode *, 2> PointerMirrors;
  // A narrow position is zero-extended into Position and also written back to
  // memory at the latch. The emitter must preserve that store after a skip.
  PHINode *NarrowPosition = nullptr;
  StoreInst *PositionStore = nullptr;
};

static GetElementPtrInst *getByteSearchGEP(Value *V) {
  auto *GEP = dyn_cast<GetElementPtrInst>(V);
  if (!GEP || !GEP->isInBounds() || GEP->getNumIndices() != 1 ||
      !GEP->getSourceElementType()->isIntegerTy(8))
    return nullptr;
  return GEP;
}

// Recognize a range check on the default path. A parser may dispatch
// line endings first and then check for other control bytes.
static bool addByteSearchStops(Value *Condition, LoadInst *Load,
                               bool ContinueIfTrue, APInt &Stops) {
  auto AddComparison = [&](Value *V) {
    auto *Cmp = dyn_cast<ICmpInst>(V);
    if (!Cmp || Cmp->getOperand(0) != Load || Cmp->hasPoisonGeneratingFlags())
      return false;
    auto *C = dyn_cast<ConstantInt>(Cmp->getOperand(1));
    if (!C)
      return false;
    for (unsigned I = 0; I != 256; ++I)
      if (ICmpInst::compare(APInt(8, I), C->getValue(), Cmp->getPredicate()) !=
          ContinueIfTrue)
        Stops.setBit(I);
    return true;
  };
  if (auto *Op = dyn_cast<BinaryOperator>(Condition))
    return Op->getOpcode() ==
               (ContinueIfTrue ? Instruction::And : Instruction::Or) &&
           !Op->hasPoisonGeneratingFlags() && AddComparison(Op->getOperand(0)) &&
           AddComparison(Op->getOperand(1));
  return AddComparison(Condition);
}

// Only bypass the default switch edge and an optional range check. All
// special cases, including escapes, resume the original scalar code.
static bool matchOrdinaryBytePath(ByteSearch &S, Loop &L, Value *Next,
                                  SwitchInst &Switch) {
  BasicBlock *Header = L.getHeader();
  BasicBlock *Latch = L.getLoopLatch();
  BasicBlock *Pred = Header;
  for (auto Case : Switch.cases())
    S.StopBytes.setBit(Case.getCaseValue()->getZExtValue());
  if (Switch.getDefaultDest() != Latch) {
    Pred = Switch.getDefaultDest();
    auto *Br = dyn_cast<CondBrInst>(Pred->getTerminator());
    if (!L.contains(Pred) || !Br || Pred->getSinglePredecessor() != Header ||
        (Br->getSuccessor(0) != Latch && Br->getSuccessor(1) != Latch) ||
        !addByteSearchStops(Br->getCondition(), S.Load,
                            Br->getSuccessor(0) == Latch, S.StopBytes))
      return false;
  }

  auto Pure = [&](BasicBlock *Block) {
    for (Instruction &I : *Block) {
      if (I.isTerminator() || &I == S.Load || &I == S.PositionStore ||
          isa<PHINode, DbgInfoIntrinsic>(I))
        continue;
      if (!isa<BinaryOperator, CastInst, GetElementPtrInst, ICmpInst,
               SelectInst>(I))
        return false;
    }
    return true;
  };
  if (!Pure(Header) || !Pure(Latch) || (Pred != Header && !Pure(Pred)))
    return false;

  auto Incoming = [&](Value *V) {
    auto *Phi = dyn_cast<PHINode>(V);
    return Phi && Phi->getParent() == Latch ? Phi->getIncomingValueForBlock(Pred)
                                            : V;
  };
  if (S.Base) {
    auto *Pos = S.NarrowPosition ? S.NarrowPosition : S.Position;
    auto *Add = dyn_cast<BinaryOperator>(
        S.NarrowPosition ? cast<ZExtInst>(Next)->getOperand(0) : Next);
    if (!Add || Add->getOpcode() != Instruction::Add ||
        (!S.NarrowPosition && !Add->hasNoUnsignedWrap()) ||
        Incoming(Add->getOperand(0)) != Pos ||
        !PatternMatch::match(Add->getOperand(1), PatternMatch::m_One()))
      return false;
  } else {
    auto *GEP = getByteSearchGEP(Next);
    // GEP sign-extends narrow indices. An i1 true index means -1.
    if (!GEP || Incoming(GEP->getPointerOperand()) != S.Position ||
        GEP->getOperand(1)->getType()->isIntegerTy(1) ||
        !PatternMatch::match(GEP->getOperand(1), PatternMatch::m_One()))
      return false;
  }
  for (PHINode &Phi : Header->phis())
    if (&Phi != S.Position && &Phi != S.NarrowPosition &&
        !is_contained(S.PointerMirrors, &Phi) &&
        Incoming(Phi.getIncomingValueForBlock(Latch)) != &Phi)
      return false;
  return true;
}

// A store of the initial narrow position must already have executed on loop
// entry, with no intervening write. Limit the search to the preheader and a
// straight-line predecessor of it, as produced by loop rotation.
static bool hasByteSearchInitialStore(BasicBlock *Preheader, Value *Address,
                                      Value *Initial, Align StoreAlign) {
  auto ScanBlock = [&](BasicBlock *Block) -> std::optional<bool> {
    for (Instruction &I : llvm::reverse(*Block)) {
      if (auto *Store = dyn_cast<StoreInst>(&I))
        return Store->isSimple() && Store->getPointerOperand() == Address &&
               Store->getValueOperand() == Initial &&
               Store->getAlign() >= StoreAlign;
      if (I.mayWriteToMemory() || isa<CallBase>(I))
        return false;
    }
    return std::nullopt;
  };
  if (auto Result = ScanBlock(Preheader))
    return *Result;
  BasicBlock *Pred = Preheader->getSinglePredecessor();
  return Pred && ScanBlock(Pred).value_or(false);
}

static bool matchByteSearchNarrowState(Loop &L, ByteSearch &Search,
                                       ZExtInst *Advance) {
  auto *Initial = dyn_cast<ZExtInst>(
      Search.Position->getIncomingValueForBlock(L.getLoopPreheader()));
  if (!Initial || Initial->hasPoisonGeneratingFlags() ||
      Advance->hasPoisonGeneratingFlags() ||
      !Advance->getOperand(0)->getType()->isIntegerTy(32))
    return false;

  Value *InitialNarrow = Initial->getOperand(0);
  Value *NextNarrow = Advance->getOperand(0);
  BasicBlock *Latch = L.getLoopLatch();
  for (PHINode &Phi : L.getHeader()->phis())
    if (Phi.getIncomingValueForBlock(L.getLoopPreheader()) == InitialNarrow &&
        Phi.getIncomingValueForBlock(Latch) == NextNarrow) {
      Search.NarrowPosition = &Phi;
      break;
    }

  if (!Search.NarrowPosition)
    return false;
  for (Instruction &I : *Latch)
    if (auto *Store = dyn_cast<StoreInst>(&I)) {
      Value *Address = Store->getPointerOperand();
      if (Search.PositionStore || !Store->isSimple() ||
          Store->getPointerAddressSpace() != 0 ||
          Store->getValueOperand() != NextNarrow ||
          !L.isLoopInvariant(Address) ||
          !hasByteSearchInitialStore(L.getLoopPreheader(), Address,
                                     InitialNarrow, Store->getAlign()))
        return false;
      Search.PositionStore = Store;
    }
  return Search.PositionStore;
}

static std::optional<ByteSearch> matchByteSearch(Loop &L) {
  BasicBlock *Header = L.getHeader();
  BasicBlock *Preheader = L.getLoopPreheader();
  BasicBlock *Latch = L.getLoopLatch();
  if (!Preheader || !Latch || Latch == Header || !L.isLoopSimplifyForm() ||
      !L.getSubLoops().empty() || L.getNumBlocks() > 24)
    return std::nullopt;

  auto *LatchBr = dyn_cast<CondBrInst>(Latch->getTerminator());
  if (!LatchBr)
    return std::nullopt;
  unsigned ContinueEdge = LatchBr->getSuccessor(0) == Header ? 0 : 1;
  if (LatchBr->getSuccessor(ContinueEdge) != Header ||
      L.contains(LatchBr->getSuccessor(1 - ContinueEdge)))
    return std::nullopt;
  // A switch that only controls stores is not a search. Leave full-trip
  // loops such as conditional byte replacement to the ordinary vectorizer.
  if (L.getExitingBlock())
    return std::nullopt;
  auto *LatchTest = dyn_cast<ICmpInst>(LatchBr->getCondition());
  if (!LatchTest || LatchTest->getParent() != Latch ||
      LatchTest->hasPoisonGeneratingFlags())
    return std::nullopt;

  const DataLayout &DL = Header->getDataLayout();
  unsigned IndexBits = DL.getIndexSizeInBits(0);
  if ((IndexBits != 32 && IndexBits != 64) ||
      DL.getPointerSizeInBits(0) != IndexBits ||
      DL.isNonIntegralAddressSpace(0))
    return std::nullopt;
  auto *Switch = dyn_cast<SwitchInst>(Header->getTerminator());
  if (!Switch || Switch->getNumCases() < 2 || Switch->getNumCases() > 16)
    return std::nullopt;
  auto *Load = dyn_cast<LoadInst>(Switch->getCondition());
  if (!Load || Load->getParent() != Header || !Load->isSimple() ||
      !Load->getType()->isIntegerTy(8) || Load->getPointerAddressSpace() != 0 ||
      Load->hasPoisonGeneratingMetadata())
    return std::nullopt;

  Value *Base = nullptr;
  Value *Position = Load->getPointerOperand();
  if (auto *GEP = getByteSearchGEP(Position)) {
    Base = GEP->getPointerOperand();
    Position = GEP->getOperand(1);
    if (!L.isLoopInvariant(Base) ||
        !Position->getType()->isIntegerTy(IndexBits))
      return std::nullopt;
  }
  auto *PositionPhi = dyn_cast<PHINode>(Position);
  if (!PositionPhi || PositionPhi->getParent() != Header)
    return std::nullopt;

  Value *Next = PositionPhi->getIncomingValueForBlock(Latch);
  Value *Compared = LatchTest->getOperand(0);
  Value *Bound = LatchTest->getOperand(1);
  auto Pred = LatchTest->getPredicate();
  if (ContinueEdge == 1)
    Pred = ICmpInst::getInversePredicate(Pred);
  if (L.isLoopInvariant(Compared)) {
    std::swap(Compared, Bound);
    Pred = ICmpInst::getSwappedPredicate(Pred);
  }
  if (!L.isLoopInvariant(Bound) ||
      (Pred != ICmpInst::ICMP_NE && (!Base || Pred != ICmpInst::ICMP_ULT)))
    return std::nullopt;

  Value *Offset = nullptr;
  if (Compared != Next) {
    auto *Add = dyn_cast<BinaryOperator>(Compared);
    if (!Base || !Add || Add->getOpcode() != Instruction::Add ||
        !Add->hasNoUnsignedWrap())
      return std::nullopt;
    if (Add->getOperand(0) == Next)
      Offset = Add->getOperand(1);
    else if (Add->getOperand(1) == Next)
      Offset = Add->getOperand(0);
    if (!Offset || !L.isLoopInvariant(Offset))
      return std::nullopt;
  }

  ByteSearch Search{PositionPhi, Load, Base, Bound, Offset, APInt(256, 0), {}};
  if (Base) {
    if (auto *Advance = dyn_cast<ZExtInst>(Next))
      if (IndexBits != 64 || Offset ||
          !matchByteSearchNarrowState(L, Search, Advance))
        return std::nullopt;
    Value *Start = PositionPhi->getIncomingValueForBlock(Preheader);
    auto *StartInt = dyn_cast<ConstantInt>(Start);
    for (PHINode &Phi : Header->phis()) {
      auto *Mirror = getByteSearchGEP(Phi.getIncomingValueForBlock(Latch));
      if (!Mirror || Mirror->getPointerOperand() != Base ||
          Mirror->getOperand(1) != Next)
        continue;
      Value *Initial = Phi.getIncomingValueForBlock(Preheader);
      auto *InitialGEP = getByteSearchGEP(Initial);
      if ((StartInt && StartInt->isZero() && Initial == Base) ||
          (InitialGEP && InitialGEP->getPointerOperand() == Base &&
           InitialGEP->getOperand(1) == Start))
        Search.PointerMirrors.push_back(&Phi);
    }
  }

  if (!matchOrdinaryBytePath(Search, L, Next, *Switch) ||
      Search.StopBytes.isAllOnes())
    return std::nullopt;
  return Search;
}

// Use the same stopping predicate for the scalar prefix and vector load.
static Value *byteSearchStops(IRBuilder<> &B, Value *Byte,
                              ArrayRef<ByteScanRange> Ranges) {
  auto Constant = [&](unsigned N) -> Value * {
    if (auto *Ty = dyn_cast<FixedVectorType>(Byte->getType()))
      return B.CreateVectorSplat(Ty->getNumElements(), B.getInt8(N));
    return B.getInt8(N);
  };
  Value *Stops = nullptr;
  for (const auto &R : Ranges) {
    Value *Test;
    if (R.Begin + 1 == R.End)
      Test = B.CreateICmpEQ(Byte, Constant(R.Begin));
    else
      Test = B.CreateICmpULT(B.CreateSub(Byte, Constant(R.Begin)),
                             Constant(R.End - R.Begin));
    Stops = Stops ? B.CreateOr(Stops, Test) : Test;
  }
  return Stops;
}

// The bound need not describe the allocation. The first stopping byte, if
// any, is the final byte the scalar loop is guaranteed to read. Describe
// that prefix to llvm.speculative.load without executing a second scan.
static Function *createByteSearchOracle(Module &M, unsigned VF,
                                        ArrayRef<ByteScanRange> Ranges) {
  IRBuilder<> B(M);
  auto *Ty = FunctionType::get(B.getInt64Ty(), {B.getPtrTy()}, false);
  auto *F = Function::Create(Ty, GlobalValue::InternalLinkage,
                             "byte.search.prefix", M);
  F->addFnAttr("oracle-function");
  F->addFnAttr(Attribute::NoUnwind);
  F->addFnAttr(Attribute::NoSync);
  F->addFnAttr(Attribute::WillReturn);
  F->setMemoryEffects(MemoryEffects::argMemOnly(ModRefInfo::Ref));
  auto *Entry = BasicBlock::Create(M.getContext(), "entry", F);
  auto *Loop = BasicBlock::Create(M.getContext(), "scan", F);
  auto *Exit = BasicBlock::Create(M.getContext(), "exit", F);
  B.SetInsertPoint(Entry);
  B.CreateBr(Loop);
  B.SetInsertPoint(Loop);
  auto *I = B.CreatePHI(B.getInt64Ty(), 2);
  I->addIncoming(B.getInt64(0), Entry);
  Value *P = B.CreateGEP(B.getInt8Ty(), F->getArg(0), I);
  Value *Byte = B.CreateLoad(B.getInt8Ty(), P);
  Value *Next = B.CreateAdd(I, B.getInt64(1));
  I->addIncoming(Next, Loop);
  Value *Last = B.CreateICmpEQ(Next, B.getInt64(VF));
  B.CreateCondBr(B.CreateOr(Last, byteSearchStops(B, Byte, Ranges)), Exit, Loop);
  B.SetInsertPoint(Exit);
  B.CreateRet(Next);
  return F;
}

enum class ByteSearchMatch { Packed, FirstLane, ReduceMax };
enum class ByteSearchAccess { Page, Aligned, Readable };

struct ByteSearchPlan {
  unsigned VF;
  unsigned MaxBytes;
  ByteSearchMatch Match;
  ByteSearchAccess Access;
};

// A loop bound alone cannot justify an overread. On targets with no page
// guarantee, restrict physical loads to a proven readable prefix instead.
static unsigned getReadableBytePrefix(const ByteSearch &S, Loop &L,
                                      DominatorTree &DT) {
  BasicBlock *PH = L.getLoopPreheader();
  Value *Start = S.Position->getIncomingValueForBlock(PH);
  if (S.Base && !PatternMatch::match(Start, PatternMatch::m_Zero()))
    return 0;
  Value *Ptr = S.Base ? S.Base : Start;
  const DataLayout &DL = PH->getDataLayout();
  bool CanBeNull;
  unsigned Size = std::min<uint64_t>(
      Ptr->getPointerDereferenceableBytes(DL, CanBeNull, nullptr), 4096);
  if (Size < 16 || CanBeNull)
    return 0;
  SimplifyQuery Q(DL, &DT, nullptr, PH->getTerminator());
  return isDereferenceablePointer(Ptr, APInt(DL.getIndexSizeInBits(0), Size), Q)
             ? Size
             : 0;
}

static void lowerByteSearch(const ByteSearch &S, ArrayRef<ByteScanRange> Ranges,
                            const ByteSearchPlan &Plan, Loop &L, LoopInfo &LI,
                            DominatorTree &DT, ScalarEvolution &SE,
                            const VectorizeOptions &Opts,
                            OptimizationRemarkEmitter &ORE) {
  BasicBlock *Check = L.getLoopPreheader();
  Function *F = Check->getParent();
  LLVMContext &Ctx = F->getContext();
  DebugLoc Loc = L.getStartLoc();
  MDNode *OrigID = L.getLoopID();
  SE.forgetTopmostLoop(&L);
  SE.forgetBlockAndLoopDispositions();
  auto *ScalarPH = SplitBlock(Check, Check->getTerminator(), &DT, &LI, nullptr,
                              "byte.search.scalar.ph");
  auto *VectorPH = BasicBlock::Create(Ctx, "byte.search.ph", F, ScalarPH);
  auto *Body = BasicBlock::Create(Ctx, "byte.search.body", F, ScalarPH);
  auto *Exit = BasicBlock::Create(Ctx, "byte.search.exit", F, ScalarPH);
  Instruction *OldBr = Check->getTerminator();
  IRBuilder<> B(OldBr);
  B.SetCurrentDebugLocation(Loc);
  auto *IndexTy = F->getDataLayout().getIndexType(B.getPtrTy());
  auto Int = [&](uint64_t N) { return ConstantInt::get(IndexTy, N); };
  auto *Width = Int(Plan.VF);
  bool AlignLoads = Plan.Access == ByteSearchAccess::Aligned;
  bool StayOnPage = Plan.Access == ByteSearchAccess::Page;
  // The page guard and all physical loads must use the same address
  // even if an incoming pointer or index has an undef component.
  auto Stable = [&](Value *V) -> Value * {
    return isGuaranteedNotToBeUndefOrPoison(V, nullptr, OldBr, &DT)
               ? V
               : B.CreateFreeze(V);
  };
  Value *Start = Stable(S.Position->getIncomingValueForBlock(ScalarPH));
  Value *Base = S.Base ? Stable(S.Base) : nullptr;
  Value *Ptr = Base ? B.CreateGEP(B.getInt8Ty(), Base, Start) : Start;
  Value *Pos = S.Base ? Start : B.CreatePtrToAddr(Start);
  if (S.Offset)
    Pos = B.CreateAdd(Pos, S.Offset);
  Value *End = S.Base ? S.Bound : B.CreatePtrToAddr(S.Bound);
  Value *Remaining =
      S.Base ? B.CreateBinaryIntrinsic(Intrinsic::usub_sat, End, Pos)
             : B.CreateSub(End, Pos);
  // An early exit might make the scalar latch and its bound dead.
  Remaining = B.CreateFreeze(Remaining);
  // Leave one scalar iteration, preserving all exits and their live-outs.
  Value *Addr = B.CreatePtrToAddr(Ptr);
  Value *Available = Int(Plan.MaxBytes);
  if (StayOnPage)
    Available = B.CreateSub(Available, B.CreateAnd(Addr, Plan.MaxBytes - 1));
  Value *Skip = Int(0);
  Value *Safe = nullptr;
  if (AlignLoads) {
    // Stay within a single tag granule on targets such as AArch64. A
    // successful check also covers subsequent VF-byte steps from Aligned.
    Skip = B.CreateAnd(B.CreateNeg(Addr), Plan.VF - 1);
    Value *Aligned = B.CreateGEP(B.getInt8Ty(), Ptr, Skip);
    Safe = B.CreateIntrinsic(Intrinsic::can_load_speculatively, {B.getPtrTy()},
                             {Aligned, B.getInt64(Plan.VF)});
  }
  Value *Need = B.CreateAdd(Skip, Width);
  Value *Room;
  Value *Limit = nullptr;
  if (StayOnPage && Plan.VF == 16 && !S.Base) {
    // For short inputs, use a single comparison against the number of
    // bytes we can actually scan. Reuse the limit in the loop latch.
    Value *Span =
        B.CreateBinaryIntrinsic(Intrinsic::usub_sat, Remaining, Int(1));
    Limit = B.CreateBinaryIntrinsic(Intrinsic::umin, Available, Span);
    Room = B.CreateICmpUGE(Limit, Need);
  } else {
    Room = B.CreateAnd(B.CreateICmpUGT(Remaining, Need),
                       B.CreateICmpUGE(Available, Need));
  }
  if (Safe)
    Room = B.CreateAnd(Room, Safe);
  if (S.PositionStore) {
    // Exclude overlapping induction stores, including a field beginning
    // up to three bytes before the searched range.
    Value *Dest = B.CreatePtrToAddr(S.PositionStore->getPointerOperand());
    Value *Distance = B.CreateSub(B.CreateAdd(Dest, B.getInt64(3)), Addr);
    Value *NoOverlap =
        B.CreateICmpUGE(Distance, B.getInt64(Plan.MaxBytes + 3));
    Value *NoWrap =
        B.CreateICmpULT(Start, B.getInt64((1ULL << 32) - Plan.MaxBytes));
    Room = B.CreateAnd(Room, B.CreateAnd(NoOverlap, NoWrap));
  }
  BasicBlock *PrefixExit = nullptr;
  PHINode *PrefixHit = nullptr;
  SmallVector<DominatorTree::UpdateType, 16> Updates;
  Loop *Parent = L.getParentLoop();
  auto AddLoop = [&](BasicBlock *Header) {
    Loop *New = LI.AllocateLoop();
    if (Parent)
      Parent->addChildLoop(New);
    else
      LI.addTopLevelLoop(New);
    New->addBasicBlockToLoop(Header, LI);
    return New;
  };
  auto RecordEdges = [&](BasicBlock *From) {
    for (auto *To : successors(From))
      Updates.push_back({DominatorTree::Insert, From, To});
  };
  if (AlignLoads) {
    // Do not read the first aligned block until all preceding bytes have
    // been checked. A stop in this prefix resumes at the matching byte.
    auto Block = [&](StringRef Name) {
      return BasicBlock::Create(Ctx, Name, F, VectorPH);
    };
    auto *PH = Block("byte.search.align.ph");
    auto *Head = Block("byte.search.align");
    auto *Step = Block("byte.search.peel");
    PrefixExit = Block("byte.search.align.exit");
    B.CreateCondBr(Room, PH, ScalarPH);
    B.SetInsertPoint(PH);
    B.CreateBr(Head);
    B.SetInsertPoint(Head);
    auto *I = B.CreatePHI(IndexTy, 2);
    I->addIncoming(Int(0), PH);
    B.CreateCondBr(B.CreateICmpEQ(I, Skip), VectorPH, Step);
    B.SetInsertPoint(Step);
    Value *P = B.CreateGEP(B.getInt8Ty(), Ptr, I);
    Value *Byte = B.CreateLoad(B.getInt8Ty(), P);
    I->addIncoming(B.CreateAdd(I, Int(1)), Step);
    B.CreateCondBr(byteSearchStops(B, Byte, Ranges), PrefixExit, Head);
    B.SetInsertPoint(PrefixExit);
    PrefixHit = B.CreatePHI(IndexTy, 1);
    PrefixHit->addIncoming(I, Step);
    if (Parent) {
      Parent->addBasicBlockToLoop(PH, LI);
      Parent->addBasicBlockToLoop(PrefixExit, LI);
    }
    Loop *Peel = AddLoop(Head);
    Peel->addBasicBlockToLoop(Step, LI);
    LoopVectorizeHints(Opts, Peel, false, ORE).setAlreadyVectorized();
    for (BasicBlock *BB : {PH, Head, Step})
      RecordEdges(BB);
  } else {
    B.CreateCondBr(Room, VectorPH, ScalarPH);
  }
  OldBr->eraseFromParent();
  Updates.push_back(
      {DominatorTree::Insert, Check, Check->getTerminator()->getSuccessor(0)});

  B.SetInsertPoint(VectorPH);
  if (!Limit)
    Limit = B.CreateBinaryIntrinsic(Intrinsic::umin, Available,
                                    B.CreateSub(Remaining, Int(1)));
  B.CreateBr(Body);

  B.SetInsertPoint(Body);
  auto *Index = B.CreatePHI(IndexTy, 2, "byte.search.index");
  Index->addIncoming(Skip, VectorPH);
  Value *Address = B.CreateGEP(B.getInt8Ty(), Ptr, Index);
  auto *VecTy = FixedVectorType::get(B.getInt8Ty(), Plan.VF);
  Function *Oracle = createByteSearchOracle(*F->getParent(), Plan.VF, Ranges);
  auto *Bytes = B.CreateIntrinsic(
      Intrinsic::speculative_load, {VecTy, B.getPtrTy()},
      {Address, B.getFalse(), Oracle, Address});
  if (AlignLoads)
    cast<CallInst>(Bytes)->addParamAttr(
        0, Attribute::getWithAlignment(Ctx, Align(Plan.VF)));
  // Unread lanes are poison. Freeze before reduction so they cannot affect
  // the known first hit or the all-clear mask of a full ordinary block.
  Value *Mask = B.CreateFreeze(byteSearchStops(B, Bytes, Ranges));
  // Use a native movemask when available. Other targets can find the
  // first matching lane directly, without materializing a packed mask.
  Value *Result, *Clear;
  if (Plan.Match == ByteSearchMatch::Packed) {
    Result = B.CreateBitCast(Mask, B.getIntNTy(Plan.VF));
    Clear = B.CreateIsNull(Result);
  } else if (Plan.Match == ByteSearchMatch::FirstLane) {
    Result = B.CreateIntrinsic(Intrinsic::experimental_cttz_elts,
                               {B.getInt32Ty(), Mask->getType()},
                               {Mask, B.getFalse()});
    Clear = B.CreateICmpEQ(Result, B.getInt32(Plan.VF));
  } else {
    // Let the earliest match win a horizontal maximum. Zero means all
    // lanes were clear, including on big-endian targets.
    SmallVector<Constant *, 32> Ranks;
    for (unsigned I = Plan.VF; I; --I)
      Ranks.push_back(B.getInt8(I));
    Value *Rank = B.CreateSelect(Mask, ConstantVector::get(Ranks),
                                 Constant::getNullValue(VecTy));
    Result = B.CreateIntMaxReduce(Rank);
    Clear = B.CreateIsNull(Result);
  }
  Value *Next = B.CreateAdd(Index, Width);
  Index->addIncoming(Next, Body);
  Value *More = B.CreateICmpULE(B.CreateAdd(Next, Width), Limit);
  B.CreateCondBr(B.CreateAnd(Clear, More), Body, Exit);

  B.SetInsertPoint(Exit);
  auto Close = [&](Value *V) -> Value * {
    auto *Phi = B.CreatePHI(V->getType(), 1);
    Phi->addIncoming(V, Body);
    return Phi;
  };
  Value *LastIndex = Close(Index);
  Value *First = Close(Result);
  if (Plan.Match == ByteSearchMatch::Packed)
    First = B.CreateBinaryIntrinsic(Intrinsic::cttz, First, B.getFalse());
  else if (Plan.Match == ByteSearchMatch::ReduceMax)
    First = B.CreateSub(B.getInt8(Plan.VF), First);
  Value *Advance = B.CreateAdd(LastIndex, B.CreateZExtOrTrunc(First, IndexTy));
  if (PrefixExit) {
    auto *Join = BasicBlock::Create(Ctx, "byte.search.join", F, ScalarPH);
    B.CreateBr(Join);
    B.SetInsertPoint(PrefixExit);
    B.CreateBr(Join);
    B.SetInsertPoint(Join);
    auto *Count = B.CreatePHI(IndexTy, 2);
    Count->addIncoming(Advance, Exit);
    Count->addIncoming(PrefixHit, PrefixExit);
    Advance = Count;
    if (Parent)
      Parent->addBasicBlockToLoop(Exit, LI);
    RecordEdges(PrefixExit);
    RecordEdges(Exit);
    Exit = Join;
  }
  Value *Resume = S.Base ? B.CreateAdd(Start, Advance)
                         : B.CreateGEP(B.getInt8Ty(), Start, Advance);

  Value *Mirror = S.PointerMirrors.empty()
                      ? nullptr
                      : B.CreateGEP(B.getInt8Ty(), Base, Resume);
  BasicBlock *Done = Exit;
  Value *Narrow = nullptr;
  if (S.PositionStore) {
    Done = BasicBlock::Create(Ctx, "byte.search.store", F, ScalarPH);
    Narrow = B.CreateTrunc(Resume, B.getInt32Ty());
    // The wrap guard makes the stored position the only induction value
    // needed at the join, just as in the original loop.
    Resume = B.CreateZExt(Narrow, B.getInt64Ty());
    B.CreateCondBr(B.CreateIsNull(Advance), ScalarPH, Done);
    B.SetInsertPoint(Done);
    B.CreateAlignedStore(Narrow, S.PositionStore->getPointerOperand(),
                         S.PositionStore->getAlign());
  }
  B.CreateBr(ScalarPH);
  B.SetInsertPoint(&ScalarPH->front());
  auto Merge = [&](PHINode *Phi, Value *Updated) {
    auto *V = B.CreatePHI(Phi->getType(), 3, "byte.search.resume");
    V->addIncoming(Phi->getIncomingValueForBlock(ScalarPH), Check);
    V->addIncoming(Updated, Exit);
    if (Done != Exit)
      V->addIncoming(Updated, Done);
    Phi->setIncomingValueForBlock(ScalarPH, V);
  };
  Merge(S.Position, Resume);
  if (Narrow)
    Merge(S.NarrowPosition, Narrow);
  for (auto *Phi : S.PointerMirrors)
    Merge(Phi, Mirror);

  auto *VL = AddLoop(Body);
  if (Parent) {
    Parent->addBasicBlockToLoop(VectorPH, LI);
    Parent->addBasicBlockToLoop(Exit, LI);
    if (Done != Exit)
      Parent->addBasicBlockToLoop(Done, LI);
  }
  for (BasicBlock *BB : {VectorPH, Body, Exit})
    RecordEdges(BB);
  if (Done != Exit)
    RecordEdges(Done);
  DT.applyUpdates(Updates);
  for (auto [NewLoop, Followup] :
       {std::pair{VL, "llvm.loop.vectorize.followup_vectorized"},
        std::pair{&L, "llvm.loop.vectorize.followup_epilogue"}}) {
    if (auto ID = makeFollowupLoopID(
            OrigID, {"llvm.loop.vectorize.followup_all", Followup}))
      NewLoop->setLoopID(*ID);
    else
      LoopVectorizeHints(Opts, NewLoop, false, ORE).setAlreadyVectorized();
  }
  ORE.emit([&] {
    return OptimizationRemark(LV_NAME, "VectorizedByteSearch", Loc,
                              L.getHeader())
           << "vectorized early-exit byte search (vectorization width: "
           << ore::NV("VectorizationFactor", Plan.VF) << ")";
  });
}

static bool tryVectorizeByteSearch(Loop &L, LoopInfo &LI, DominatorTree &DT,
                                   ScalarEvolution &SE, TargetTransformInfo &TTI,
                                   const VectorizeOptions &Opts,
                                   OptimizationRemarkEmitter &ORE) {
  Function &F = *L.getHeader()->getParent();
  if (F.hasFnAttribute("oracle-function") ||
      F.hasFnAttribute(Attribute::NoImplicitFloat) ||
      F.hasFnAttribute(Attribute::NullPointerIsValid) ||
      F.hasFnAttribute(Attribute::SanitizeType) ||
      F.hasFnAttribute(Attribute::SanitizeConcurrency) ||
      F.hasFnAttribute(Attribute::SanitizeAddress) ||
      F.hasFnAttribute(Attribute::SanitizeHWAddress) ||
      F.hasFnAttribute(Attribute::SanitizeMemory) ||
      F.hasFnAttribute(Attribute::SanitizeThread) ||
      F.hasFnAttribute(Attribute::SanitizeMemTag) ||
      F.hasFnAttribute(Attribute::SpeculativeLoadHardening))
    return false;
  auto Search = matchByteSearch(L);
  if (!Search)
    return false;
  if (Search->PositionStore &&
      !isGuaranteedNotToBeUndefOrPoison(
          Search->PositionStore->getPointerOperand(), nullptr,
          L.getLoopPreheader()->getTerminator(), &DT))
    return false;
  auto Ranges = getByteScanRanges(Search->StopBytes);
  if (getByteScanRangeCost(Ranges) > 7)
    return false;
  const Triple &Target = F.getParent()->getTargetTriple();
  LLVMContext &Ctx = F.getContext();
  TypeSize Reg = TTI.getRegisterBitWidth(TTI::RGK_FixedWidthVector);
  constexpr auto Kind = TTI::TCK_RecipThroughput;
  for (unsigned VF : {32u, 16u}) {
    if (Reg.getKnownMinValue() < VF * 8)
      continue;
    auto *Bytes = FixedVectorType::get(Type::getInt8Ty(Ctx), VF);
    if (!TTI.isTypeLegal(Bytes))
      continue;
    auto *Mask = FixedVectorType::get(Type::getInt1Ty(Ctx), VF);
    InstructionCost Compare = TTI.getCmpSelInstrCost(
        Instruction::ICmp, Bytes, Mask, ICmpInst::ICMP_EQ, Kind);
    if (!Compare.isValid() || Compare > 1)
      continue;
    ByteSearchMatch Match;
    if (Target.isX86() || Target.isWasm() || Target.isLoongArch()) {
      auto *Word = IntegerType::get(Ctx, VF);
      InstructionCost Pack = TTI.getCastInstrCost(
          Instruction::BitCast, Word, Mask, TTI::CastContextHint::None, Kind);
      if (!F.getDataLayout().isLittleEndian() || !Pack.isValid() || Pack > 1)
        continue;
      Match = ByteSearchMatch::Packed;
    } else {
      InstructionCost First = TTI.getIntrinsicInstrCost(
          {Intrinsic::experimental_cttz_elts, Type::getInt32Ty(Ctx),
           {Mask, Type::getInt1Ty(Ctx)}},
          Kind);
      if (First.isValid() && First <= VF / 2)
        Match = ByteSearchMatch::FirstLane;
      else {
        InstructionCost Reduce = TTI.getMinMaxReductionCost(
            Intrinsic::umax, Bytes, FastMathFlags(), Kind);
        if (!Reduce.isValid() || Reduce + getByteScanRangeCost(Ranges) > VF)
          continue;
        Match = ByteSearchMatch::ReduceMax;
      }
    }

    // AArch64 requires aligned accesses within a tag granule. On X86 and
    // hosted RISC-V retain the page guard, even with an untrusted bound.
    // Elsewhere the entire vector must be in known readable storage.
    ByteSearchAccess Access;
    unsigned MaxBytes = 4096;
    if (TTI.isLegalSpeculativeLoad(Bytes, 0)) {
      Access = ByteSearchAccess::Aligned;
    } else if (Target.isX86()) {
      Access = ByteSearchAccess::Page;
    } else if (Target.isRISCV() &&
               (Target.isOSLinux() || Target.isOSFreeBSD()) &&
               TTI.getMinPageSize()) {
      MaxBytes = std::min(MaxBytes, *TTI.getMinPageSize());
      if (!isPowerOf2_32(MaxBytes))
        continue;
      Access = ByteSearchAccess::Page;
    } else {
      MaxBytes = getReadableBytePrefix(*Search, L, DT);
      Access = ByteSearchAccess::Readable;
    }
    if (MaxBytes < VF)
      continue;
    Align LoadAlign(Access == ByteSearchAccess::Aligned ? VF : 1);
    InstructionCost Load =
        TTI.getMemoryOpCost(Instruction::Load, Bytes, LoadAlign, 0, Kind);
    if (!Load.isValid() || Load > 2)
      continue;

    ByteSearchPlan Plan{VF, MaxBytes, Match, Access};
    lowerByteSearch(*Search, Ranges, Plan, L, LI, DT, SE, Opts, ORE);
    return true;
  }
  return false;
}

// A scan stores either the incoming (exclusive) or updated (inclusive)
// value of an integer recurrence. Other header phis must be inductions
// whose state we can advance to the scalar tail.
struct PrefixScan {
  LoadInst *Load = nullptr;
  LoadInst *Previous = nullptr;
  StoreInst *Store = nullptr;
  PHINode *Accumulator = nullptr;
  SmallVector<std::pair<PHINode *, ConstantInt *>, 2> Inductions;
  bool IsExclusive = false;
  bool CheckOverlap = false;
  bool CanExitWithCarry = false;

  // A memory recurrence resumes by reloading the preceding store. We can
  // splat the last output without also extracting it into a scalar register.
  // Keep the shuffle off the carry dependence chain for narrow vectors.
  bool useLastOutput(unsigned VF) const { return Previous && VF >= 4; }
};

static std::optional<PrefixScan> matchPrefixScan(Loop &L, ScalarEvolution &SE) {
  if (L.getNumBlocks() != 1 || !L.isLoopSimplifyForm())
    return std::nullopt;

  auto *Header = L.getHeader();
  auto *Branch = dyn_cast<CondBrInst>(Header->getTerminator());
  if (!Branch || !isa<ICmpInst>(Branch->getCondition()))
    return std::nullopt;

  PrefixScan Scan;
  for (Instruction &I : *Header) {
    if (auto *Load = dyn_cast<LoadInst>(&I)) {
      if (Scan.Previous || !Load->isSimple() ||
          Load->hasPoisonGeneratingMetadata())
        return std::nullopt;
      if (Scan.Load)
        Scan.Previous = Load;
      else
        Scan.Load = Load;
    } else if (auto *Store = dyn_cast<StoreInst>(&I)) {
      if (Scan.Store || !Store->isSimple())
        return std::nullopt;
      Scan.Store = Store;
    } else if (!isa<PHINode, GetElementPtrInst, CastInst, ICmpInst,
                    DbgInfoIntrinsic, CondBrInst>(&I) &&
               I.getOpcode() != Instruction::Add) {
      return std::nullopt;
    }
  }

  if (!Scan.Load || !Scan.Store)
    return std::nullopt;
  auto *Ty = dyn_cast<IntegerType>(Scan.Load->getType());
  if (!Ty || !isPowerOf2_32(Ty->getBitWidth()) || Ty->getBitWidth() < 8 ||
      Ty->getBitWidth() > 64 || Scan.Store->getValueOperand()->getType() != Ty)
    return std::nullopt;

  Value *Stored = Scan.Store->getValueOperand();
  // A decoder can read the previous result from the output buffer instead
  // of carrying it in a phi. Require the exact preceding element and
  // load both operands before the store.
  if (Scan.Previous) {
    using namespace PatternMatch;
    if (!Scan.Load->comesBefore(Scan.Store) ||
        !Scan.Previous->comesBefore(Scan.Store) ||
        !match(Stored, m_c_Add(m_Specific(Scan.Load),
                               m_Specific(Scan.Previous))))
      return std::nullopt;
    auto IsPrevious = [&](LoadInst *LI) {
      auto *GEP = dyn_cast<GetElementPtrInst>(LI->getPointerOperand());
      if (!GEP || GEP->getPointerOperand() != Scan.Store->getPointerOperand())
        return false;
      const DataLayout &DL = Header->getDataLayout();
      APInt Offset(DL.getIndexTypeSizeInBits(GEP->getType()), 0);
      return GEP->accumulateConstantOffset(DL, Offset) &&
             Offset == -APInt(Offset.getBitWidth(), Ty->getBitWidth() / 8);
    };
    if (IsPrevious(Scan.Load))
      std::swap(Scan.Load, Scan.Previous);
    else if (!IsPrevious(Scan.Previous))
      return std::nullopt;
  }
  // Reject unrelated loops before querying ScalarEvolution for their IVs.
  using namespace PatternMatch;
  if (!Scan.Previous && !isa<PHINode>(Stored) &&
      !match(Stored, m_c_Add(m_Specific(Scan.Load), m_Value())))
    return std::nullopt;

  for (PHINode &Phi : Header->phis()) {
    Value *Next = Phi.getIncomingValueForBlock(Header);
    if (match(Next, m_c_Add(m_Specific(&Phi), m_Specific(Scan.Load))) &&
        (Stored == &Phi || Stored == Next)) {
      Scan.Accumulator = &Phi;
      Scan.IsExclusive = Stored == &Phi;
      continue;
    }

    if (!SE.isSCEVable(Phi.getType()))
      return std::nullopt;
    auto *AR = dyn_cast<SCEVAddRecExpr>(SE.getSCEV(&Phi));
    if (!AR || AR->getLoop() != &L || !AR->isAffine())
      return std::nullopt;
    auto *Step = dyn_cast<SCEVConstant>(AR->getStepRecurrence(SE));
    if (!Step)
      return std::nullopt;
    Scan.Inductions.emplace_back(&Phi, Step->getValue());
  }

  if (!Scan.Accumulator && !Scan.Previous)
    return std::nullopt;
  return Scan;
}

static SmallVector<int, 16> getPrefixShiftMask(unsigned VF, unsigned Shift) {
  SmallVector<int, 16> Mask;
  for (unsigned I = 0; I != VF; ++I)
    Mask.push_back(VF - Shift + I);
  return Mask;
}

static bool isProfitablePrefixScan(const PrefixScan &Scan, FixedVectorType *Ty,
                                   const TargetTransformInfo &TTI) {
  constexpr auto Kind = TTI::TCK_RecipThroughput;
  unsigned VF = Ty->getNumElements();
  auto MemoryCost = [&](Type *MemTy) {
    return TTI.getMemoryOpCost(Instruction::Load, MemTy, Scan.Load->getAlign(),
                               Scan.Load->getPointerAddressSpace(), Kind) +
           TTI.getMemoryOpCost(Instruction::Store, MemTy, Scan.Store->getAlign(),
                               Scan.Store->getPointerAddressSpace(), Kind);
  };
  auto AddCost = [&](Type *AddTy) {
    return TTI.getArithmeticInstrCost(Instruction::Add, AddTy, Kind);
  };

  // Some backends charge the generic scalarization cost for every shuffle.
  // For legal 128-bit vectors these particular masks lower directly to
  // NEON vext/vdup, LSX byte shifts/replicates or Wasm SIMD shuffles.
  const Triple &Target = Scan.Load->getModule()->getTargetTriple();
  bool NativeShifts = Ty->getPrimitiveSizeInBits() == 128 &&
                      (Target.isARM() || Target.isThumb() ||
                       Target.isLoongArch() || Target.isWasm());
  auto ShuffleCost = [&](TTI::ShuffleKind K, ArrayRef<int> Mask) {
    return NativeShifts ? InstructionCost(1)
                        : TTI.getShuffleCost(K, Ty, Ty, Kind, Mask);
  };

  SmallVector<int, 16> Last(VF, VF - 1);
  unsigned CarryAdds = Scan.useLastOutput(VF) ? 1 : 2;
  InstructionCost Cost =
      MemoryCost(Ty) + CarryAdds * AddCost(Ty) +
      ShuffleCost(TTI::SK_PermuteSingleSrc, Last);
  for (unsigned Shift = 1; Shift < VF; Shift *= 2)
    Cost += AddCost(Ty) +
            ShuffleCost(TTI::SK_PermuteTwoSrc, getPrefixShiftMask(VF, Shift));
  if (Scan.IsExclusive && VF > 2)
    Cost += ShuffleCost(TTI::SK_PermuteTwoSrc, getPrefixShiftMask(VF, 1));

  // One induction update, comparison and branch are paid per vector trip.
  InstructionCost ScalarCost = MemoryCost(Ty->getElementType()) +
                               AddCost(Ty->getElementType());
  return Cost.isValid() && ScalarCost.isValid() &&
         Cost + 3 < VF * (ScalarCost + 3);
}

static void lowerPrefixScan(const PrefixScan &Scan, FixedVectorType *VecTy,
                            Value *BackedgeCount, unsigned MinBackedges,
                            Value *LoadStart, Value *StoreStart, Loop &L,
                            LoopInfo &LI, DominatorTree &DT, ScalarEvolution &SE,
                            const VectorizeOptions &Opts,
                            OptimizationRemarkEmitter &ORE) {
  auto *Check = L.getLoopPreheader();
  auto *F = Check->getParent();
  auto *IndexTy = cast<IntegerType>(BackedgeCount->getType());
  auto *ElemTy = VecTy->getElementType();
  unsigned VF = VecTy->getNumElements();
  auto *Width = ConstantInt::get(IndexTy, VF);
  DebugLoc Loc = L.getStartLoc();
  MDNode *OrigID = L.getLoopID();

  SE.forgetTopmostLoop(&L);
  SE.forgetBlockAndLoopDispositions();
  auto *ScalarPH = SplitBlock(Check, Check->getTerminator(), &DT, &LI, nullptr,
                              "prefix.scan.scalar.ph");
  auto NewBlock = [&](StringRef Name) {
    return BasicBlock::Create(F->getContext(), Name, F, ScalarPH);
  };
  auto *VectorPH = NewBlock("prefix.scan.ph");
  auto *Body = NewBlock("prefix.scan.body");
  auto *Exit = NewBlock("prefix.scan.exit");
  auto *OldBr = Check->getTerminator();
  IRBuilder<> B(OldBr);
  B.SetCurrentDebugLocation(Loc);
  if (!isGuaranteedNotToBeUndefOrPoison(BackedgeCount, nullptr, OldBr, &DT))
    BackedgeCount = B.CreateFreeze(BackedgeCount);

  // If the only live-out is the running sum, a whole number of vectors
  // can return the carry directly. A wrapped trip count takes the scalar
  // path. Otherwise leave at least one iteration to produce the live-outs.
  Value *Count = BackedgeCount;
  if (Scan.CanExitWithCarry)
    Count = B.CreateAdd(Count, ConstantInt::get(IndexTy, 1));
  Value *Limit = B.CreateAnd(Count, ConstantInt::getSigned(IndexTy, -int64_t(VF)),
                             "prefix.scan.limit");
  Value *Run = B.CreateICmpUGE(Count, ConstantInt::get(IndexTy, MinBackedges));
  if (Scan.CheckOverlap) {
    // For two forward unit-stride streams, only a store ahead of this
    // load but inside its vector can clobber a later lane's input. The
    // next vector still reads after all the preceding vector's stores.
    LoadStart = B.CreateFreeze(LoadStart);
    StoreStart = B.CreateFreeze(StoreStart);
    Value *Distance =
        B.CreateSub(B.CreatePtrToAddr(StoreStart), B.CreatePtrToAddr(LoadStart));
    unsigned Span = VF * (ElemTy->getIntegerBitWidth() / 8);
    Value *Bytes = ConstantInt::get(Distance->getType(), Span);
    Run = B.CreateAnd(Run, B.CreateOr(B.CreateIsNull(Distance),
                                     B.CreateICmpUGE(Distance, Bytes)));
  }
  B.CreateCondBr(Run, VectorPH, ScalarPH);
  OldBr->eraseFromParent();

  B.SetInsertPoint(VectorPH);
  Value *Initial;
  if (Scan.Previous) {
    Value *Prev = B.CreateGEP(ElemTy, StoreStart, B.getInt32(-1));
    Initial = B.CreateAlignedLoad(ElemTy, Prev, Scan.Previous->getAlign());
  } else {
    Initial = Scan.Accumulator->getIncomingValueForBlock(ScalarPH);
  }
  Value *Seed = B.CreateVectorSplat(VF, Initial);
  B.CreateBr(Body);

  B.SetInsertPoint(Body);
  auto *Offset = B.CreatePHI(IndexTy, 2, "prefix.scan.offset");
  auto *Carry = B.CreatePHI(VecTy, 2, "prefix.scan.carry");
  Offset->addIncoming(ConstantInt::get(IndexTy, 0), VectorPH);
  Carry->addIncoming(Seed, VectorPH);

  auto Address = [&](Value *Start) {
    auto *PtrIndexTy = F->getDataLayout().getIndexType(Start->getType());
    return B.CreateGEP(ElemTy, Start, B.CreateZExtOrTrunc(Offset, PtrIndexTy));
  };
  Value *LoadAddr = Address(LoadStart);
  Value *StoreAddr = Address(StoreStart);
  Value *Partial = B.CreateAlignedLoad(VecTy, LoadAddr, Scan.Load->getAlign());
  Value *Zero = Constant::getNullValue(VecTy);
  // These adds may regroup even a flagged scalar recurrence. The wrapping
  // adds preserve every defined result without introducing new poison.
  Value *FirstShift = nullptr;
  for (unsigned Shift = 1; Shift < VF; Shift *= 2) {
    Value *Shifted =
        B.CreateShuffleVector(Zero, Partial, getPrefixShiftMask(VF, Shift));
    if (Shift == 1)
      FirstShift = Shifted;
    Partial = B.CreateAdd(Partial, Shifted, "prefix.scan.partial");
  }

  Value *Output = Partial;
  if (Scan.IsExclusive)
    Output = VF == 2 ? FirstShift
                     : B.CreateShuffleVector(Zero, Partial,
                                             getPrefixShiftMask(VF, 1));
  Output = B.CreateAdd(Output, Carry);

  SmallVector<int, 16> Last(VF, VF - 1);
  Value *NextCarry;
  if (Scan.useLastOutput(VF))
    NextCarry = B.CreateShuffleVector(Output, Last, "prefix.scan.next.carry");
  else
    NextCarry = B.CreateAdd(Carry, B.CreateShuffleVector(Partial, Last),
                            "prefix.scan.next.carry");
  B.CreateAlignedStore(Output, StoreAddr, Scan.Store->getAlign());
  Value *NextOffset = B.CreateAdd(Offset, Width);
  Offset->addIncoming(NextOffset, Body);
  Carry->addIncoming(NextCarry, Body);
  B.CreateCondBr(B.CreateICmpNE(NextOffset, Limit), Body, Exit);

  B.SetInsertPoint(Exit);
  auto *FinalCarry = B.CreatePHI(VecTy, 1, "prefix.scan.final.carry");
  FinalCarry->addIncoming(NextCarry, Body);
  Value *FinalSum = B.CreateExtractElement(FinalCarry, B.getInt32(0));
  auto *Done = L.getUniqueExitBlock();
  if (Scan.CanExitWithCarry) {
    B.CreateCondBr(B.CreateICmpEQ(Count, Limit), Done, ScalarPH);
    for (PHINode &Phi : Done->phis())
      Phi.addIncoming(FinalSum, Exit);
  } else {
    B.CreateBr(ScalarPH);
  }
  auto *ExitBr = Exit->getTerminator();

  auto Resume = [&](PHINode *Phi, Value *ValueFromVector) {
    B.SetInsertPoint(ScalarPH->begin());
    auto *Merged = B.CreatePHI(Phi->getType(), 2, "prefix.scan.resume");
    Merged->addIncoming(Phi->getIncomingValueForBlock(ScalarPH), Check);
    Merged->addIncoming(ValueFromVector, Exit);
    Phi->setIncomingValueForBlock(ScalarPH, Merged);
  };
  if (Scan.Accumulator)
    Resume(Scan.Accumulator, FinalSum);
  for (auto [Phi, Step] : Scan.Inductions) {
    B.SetInsertPoint(ExitBr);
    Value *Start = Phi->getIncomingValueForBlock(ScalarPH);
    Value *Delta =
        B.CreateMul(B.CreateZExtOrTrunc(Limit, Step->getType()), Step);
    Value *End = Start->getType()->isPointerTy() ? B.CreatePtrAdd(Start, Delta)
                                                : B.CreateAdd(Start, Delta);
    Resume(Phi, End);
  }

  auto *VectorLoop = LI.AllocateLoop();
  if (auto *Parent = L.getParentLoop()) {
    Parent->addChildLoop(VectorLoop);
    Parent->addBasicBlockToLoop(VectorPH, LI);
    Parent->addBasicBlockToLoop(Exit, LI);
  } else {
    LI.addTopLevelLoop(VectorLoop);
  }
  VectorLoop->addBasicBlockToLoop(Body, LI);
  DT.applyUpdates({{DominatorTree::Insert, Check, VectorPH},
                   {DominatorTree::Insert, VectorPH, Body},
                   {DominatorTree::Insert, Body, Body},
                   {DominatorTree::Insert, Body, Exit},
                   {DominatorTree::Insert, Exit, ScalarPH}});

  if (Scan.CanExitWithCarry) {
    DT.insertEdge(Exit, Done);
    formDedicatedExitBlocks(&L, &DT, &LI, nullptr, /*PreserveLCSSA=*/true);
  }

  for (auto [NewLoop, Followup] :
       {std::pair{VectorLoop, "llvm.loop.vectorize.followup_vectorized"},
        std::pair{&L, "llvm.loop.vectorize.followup_epilogue"}}) {
    if (auto ID = makeFollowupLoopID(
            OrigID, {"llvm.loop.vectorize.followup_all", Followup})) {
      NewLoop->setLoopID(*ID);
    } else {
      if (OrigID)
        NewLoop->setLoopID(OrigID);
      LoopVectorizeHints(Opts, NewLoop, false, ORE).setAlreadyVectorized();
      // Avoid duplicating the shuffle tree or adding another remainder.
      // Keep unrolling available on a separately costed short scalar path.
      if (NewLoop == VectorLoop || MinBackedges == VF)
        addStringMetadataToLoop(NewLoop, "llvm.loop.unroll.runtime.disable");
    }
  }
  ORE.emit([&] {
    return OptimizationRemark(LV_NAME, "VectorizedPrefixScan", Loc,
                              L.getHeader())
           << "vectorized integer prefix scan (vectorization width: "
           << ore::NV("VectorizationFactor", VF) << ")";
  });
}

static bool
tryVectorizePrefixScan(Loop &L, LoopInfo &LI, DominatorTree &DT,
                       ScalarEvolution &SE, AAResults &AA,
                       TargetTransformInfo &TTI, const VectorizeOptions &Opts,
                       const LoopVectorizeHints &Hints,
                       OptimizationRemarkEmitter &ORE) {
  auto &F = *L.getHeader()->getParent();
  if (F.hasFnAttribute(Attribute::NoImplicitFloat) ||
      F.hasFnAttribute(Attribute::SanitizeType) ||
      F.hasFnAttribute(Attribute::SanitizeConcurrency) ||
      F.hasFnAttribute(Attribute::SanitizeAddress) ||
      F.hasFnAttribute(Attribute::SanitizeHWAddress) ||
      F.hasFnAttribute(Attribute::SanitizeMemory) ||
      F.hasFnAttribute(Attribute::SanitizeThread) ||
      F.hasFnAttribute(Attribute::SanitizeMemTag))
    return false;
  auto Scan = matchPrefixScan(L, SE);
  if (!Scan || !TTI.isLegalToVectorizeLoad(Scan->Load) ||
      !TTI.isLegalToVectorizeStore(Scan->Store))
    return false;

  auto *BTC = SE.getBackedgeTakenCount(&L);
  if (isa<SCEVCouldNotCompute>(BTC))
    return false;
  auto *InsertPt = L.getLoopPreheader()->getTerminator();
  SCEVExpander Expander(SE, "prefix.scan", /*PreserveLCSSA=*/true);
  if (!Expander.isSafeToExpandAt(BTC, InsertPt))
    return false;

  Value *LoadPtr = Scan->Load->getPointerOperand();
  Value *StorePtr = Scan->Store->getPointerOperand();
  auto *ElemTy = cast<IntegerType>(Scan->Load->getType());
  const DataLayout &DL = F.getDataLayout();
  if (DL.getTypeStoreSize(ElemTy) != DL.getTypeAllocSize(ElemTy))
    return false;
  PredicatedScalarEvolution PSE(SE, L);
  auto GetStart = [&](Value *Ptr) -> const SCEV * {
    unsigned AS = Ptr->getType()->getPointerAddressSpace();
    if (DL.getPointerSizeInBits(AS) != DL.getIndexSizeInBits(AS) ||
        getPtrStride(PSE, ElemTy, Ptr, &L, DT, {},
                     /*ShouldCheckWrap=*/true) != 1)
      return nullptr;
    auto *AR = cast<SCEVAddRecExpr>(SE.getSCEV(Ptr));
    const SCEV *Start = AR->getStart();
    return Expander.isSafeToExpandAt(Start, InsertPt) ? Start : nullptr;
  };
  const SCEV *LoadStart = GetStart(LoadPtr);
  const SCEV *StoreStart = GetStart(StorePtr);
  if (!LoadStart || !StoreStart)
    return false;

  // The vector loop always loads the inputs before storing any results.
  // A dependence that is safe when keeping the original instruction order
  // may be unsafe after this reordering. Query the entire memory regions,
  // not just the elements accessed in a single iteration.
  bool SameStream = LoadStart == StoreStart;
  if (!SameStream) {
    // As in LoopAccessAnalysis, account for when a fresh allocation
    // first escapes and consider accesses from different iterations.
    EarliestEscapeAnalysis EEA(DT, &LI);
    BatchAAResults BAA(AA, &EEA);
    BAA.enableCrossIterationMode();
    Scan->CheckOverlap =
        !BAA.isNoAlias(MemoryLocation::getBeforeOrAfter(LoadPtr),
                       MemoryLocation::getBeforeOrAfter(StorePtr));
  }
  if (Scan->Store->comesBefore(Scan->Load) &&
      (SameStream || Scan->CheckOverlap))
    return false;
  if (Scan->CheckOverlap &&
      (LoadPtr->getType() != StorePtr->getType() ||
       DL.isNonIntegralPointerType(LoadPtr->getType())))
    return false;

  unsigned ElemBits = ElemTy->getBitWidth();
  bool IsForced = Hints.getForce() == LoopVectorizeHints::FK_Enabled;
  bool CostX86 = !IsForced && F.getParent()->getTargetTriple().isX86();
  auto *Done = L.getUniqueExitBlock();
  bool Seeded = Scan->Accumulator && !Done->phis().empty() &&
                !isa<Constant>(Scan->Accumulator->getIncomingValueForBlock(
                    L.getLoopPreheader()));
  if (CostX86 && Seeded) {
    // Short in-place scans that feed their sum to the next call serialize
    // the scalar/vector transfers. Require evidence of a longer trip count.
    if (SameStream && ElemBits >= 32) {
      auto TC = getSmallBestKnownTC(Opts, PSE, &L, /*CanUseConstantMax=*/false);
      if (!TC || TC->getKnownMinValue() < 16)
        return false;
    }
    if (!SameStream && !Scan->CheckOverlap) {
      Value *Update = Scan->Accumulator->getIncomingValueForBlock(L.getHeader());
      Scan->CanExitWithCarry = llvm::all_of(Done->phis(), [&](PHINode &Phi) {
        return Phi.getIncomingValueForBlock(L.getHeader()) == Update;
      });
    }
  }

  auto RegBits = TTI.getRegisterBitWidth(TTI::RGK_FixedWidthVector);
  // Prefer one 128-bit lane. For disjoint i64 scans on AVX2 the extra
  // permutes pay for themselves by doubling the work per carry. A two-lane
  // exclusive scan with no live-out can reuse its first shift instead.
  unsigned MaxVF = RegBits.getKnownMinValue() / ElemBits;
  unsigned LaneVF = 128 / ElemBits;
  if (CostX86 && ElemBits == 64 && !SameStream && !Scan->CheckOverlap &&
      (!Scan->IsExclusive || Scan->CanExitWithCarry) && MaxVF >= 4 &&
      TTI.isTypeLegal(FixedVectorType::get(ElemTy, 4)))
    LaneVF = 4;
  if (MaxVF > LaneVF &&
      TTI.isTypeLegal(FixedVectorType::get(ElemTy, LaneVF)))
    MaxVF = LaneVF;
  if (Hints.getWidth().isNonZero()) {
    if (Hints.getWidth().isScalable() ||
        Hints.getWidth().getFixedValue() > RegBits.getKnownMinValue() / ElemBits)
      return false;
    MaxVF = Hints.getWidth().getFixedValue();
  }
  const APInt MaxBTC = SE.getUnsignedRange(BTC).getUnsignedMax();
  for (unsigned VF = llvm::bit_floor(MaxVF); VF >= 2; VF /= 2) {
    // Two lanes do not amortize destructive SSE shuffles, an overlap
    // check or the cost of an in-place update on x86. The unrolled
    // scalar loop is particularly efficient in these cases.
    if (CostX86 && VF == 2 && (RegBits.getKnownMinValue() <= 128 ||
                              SameStream || Scan->CheckOverlap))
      return false;

    // Passing a running sum between short scans puts both scalar/vector
    // transfers on the critical path. Keep unrolling the short scalar case.
    unsigned MinBackedges = VF;
    if (CostX86 && Seeded && !Scan->CanExitWithCarry)
      MinBackedges = std::max(VF, 8u);
    auto *VecTy = FixedVectorType::get(ElemTy, VF);
    if (MaxBTC.uge(MinBackedges) && TTI.isTypeLegal(VecTy) &&
        (IsForced || isProfitablePrefixScan(*Scan, VecTy, TTI))) {
      auto *Count = Expander.expandCodeFor(BTC, BTC->getType(), InsertPt);
      auto *Src =
          Expander.expandCodeFor(LoadStart, LoadPtr->getType(), InsertPt);
      auto *Dst =
          Expander.expandCodeFor(StoreStart, StorePtr->getType(), InsertPt);
      lowerPrefixScan(*Scan, VecTy, Count, MinBackedges, Src, Dst, L, LI, DT,
                      SE, Opts, ORE);
      return true;
    }
    if (Hints.getWidth().isNonZero())
      break;
  }
  return false;
}

} // namespace

bool LoopVectorizePass::processLoop(Loop *L) {
  const VectorizeOptions &Opts = getVectorizeOptions(*L);
  assert((Opts.enable_vplan_native_path || L->isInnermost()) &&
         "VPlan-native path is not enabled. Only process inner loops.");

  LLVM_DEBUG(dbgs() << "\nLV: Checking a loop in '"
                    << L->getHeader()->getParent()->getName() << "' from "
                    << L->getLocStr() << "\n");

  LoopVectorizeHints Hints(
      Opts, L, InterleaveOnlyWhenForced || !Opts.interleave_loops, *ORE, TTI);

  LLVM_DEBUG(
      dbgs() << "LV: Loop hints:"
             << " force="
             << (Hints.getForce() == LoopVectorizeHints::FK_Disabled
                     ? "disabled"
                     : (Hints.getForce() == LoopVectorizeHints::FK_Enabled
                            ? "enabled"
                            : "?"))
             << " width=" << Hints.getWidth()
             << " interleave=" << Hints.getInterleave() << "\n");

  // Function containing loop
  Function *F = L->getHeader()->getParent();

  // Looking at the diagnostic output is the only way to determine if a loop
  // was vectorized (other than looking at the IR or machine code), so it
  // is important to generate an optimization remark for each loop. Most of
  // these messages are generated as OptimizationRemarkAnalysis. Remarks
  // generated as OptimizationRemark and OptimizationRemarkMissed are
  // less verbose reporting vectorized loops and unvectorized loops that may
  // benefit from vectorization, respectively.

  if (!Hints.allowVectorization(L, VectorizeOnlyWhenForced ||
                                       !Opts.vectorize_loops)) {
    LLVM_DEBUG(dbgs() << "LV: Loop hints prevent vectorization.\n");
    return false;
  }

  PredicatedScalarEvolution PSE(*SE, *L);

  // Query this against the original loop and save it here because the profile
  // of the original loop header may change as the transformation happens.
  bool OptForSize = llvm::shouldOptimizeForSize(
      L->getHeader(), PSI,
      PSI && PSI->hasProfileSummary() ? &GetBFI() : nullptr,
      PGSOQueryType::IRPass,
      Hints.getForce() != LoopVectorizeHints::FK_Enabled);

  if (isa<SwitchInst>(L->getHeader()->getTerminator()) && L->isInnermost() &&
      Opts.vectorize_loops && !OptForSize && !F->hasOptSize() &&
      F->getDataLayout().isLittleEndian() && !Hints.getWidth().isNonZero() &&
      !Hints.isScalableVectorizationAlwaysPreferred() &&
      Hints.getInterleave() <= 1 &&
      !findOptionMDForLoop(L, "llvm.loop.interleave.count") &&
      !findOptionMDForLoop(L, "llvm.loop.vectorize.predicate.enable") &&
      TTI->isTypeLegal(FixedVectorType::get(Type::getInt8Ty(F->getContext()),
                                            ByteScanWidth))) {
    if (auto Scan = matchByteScan(*L)) {
      auto Classes = selectByteScanClasses(*Scan, F->getContext(), *TTI);
      if (!Classes.empty()) {
        lowerByteScan(*Scan, *L, *LI, *DT, *SE, Classes, Opts, *ORE);
        ++LoopsVectorized;
        return true;
      }
    }
  }

  if (isa<SwitchInst>(L->getHeader()->getTerminator()) &&
      Opts.enable_early_exit_vectorization && Opts.vectorize_loops &&
      !OptForSize && !F->hasOptSize() && !Hints.getWidth().isNonZero() &&
      !Hints.isScalableVectorizationAlwaysPreferred() &&
      Hints.getInterleave() <= 1 &&
      !findOptionMDForLoop(L, "llvm.loop.interleave.count") &&
      !findOptionMDForLoop(L, "llvm.loop.vectorize.predicate.enable") &&
      tryVectorizeByteSearch(*L, *LI, *DT, *SE, *TTI, Opts, *ORE)) {
    ++LoopsVectorized;
    return true;
  }

  if (L->getNumBlocks() == 1 && Opts.vectorize_loops && !OptForSize &&
      !F->hasOptSize() && !Hints.isScalableVectorizationAlwaysPreferred() &&
      Hints.getInterleave() <= 1 &&
      !findOptionMDForLoop(L, "llvm.loop.vectorize.predicate.enable") &&
      tryVectorizePrefixScan(*L, *LI, *DT, *SE, *AA, *TTI, Opts, Hints,
                             *ORE)) {
    ++LoopsVectorized;
    return true;
  }

  // Check if it is legal to vectorize the loop.
  LoopVectorizationRequirements Requirements;
  LoopVectorizationLegality LVL(Opts, L, PSE, DT, TTI, TLI, F, *LAIs, LI, ORE,
                                &Requirements, &Hints, DB, AC,
                                /*AllowRuntimeSCEVChecks=*/!OptForSize, AA);
  if (!LVL.canVectorize(Opts.enable_vplan_native_path)) {
    LLVM_DEBUG(dbgs() << "LV: Not vectorizing: Cannot prove legality.\n");
    Hints.emitRemarkWithHints();
    return false;
  }

  bool IsInnerLoop = L->isInnermost();

  // Outer loops require a computable trip count.
  if (!IsInnerLoop && isa<SCEVCouldNotCompute>(PSE.getBackedgeTakenCount())) {
    LLVM_DEBUG(dbgs() << "LV: cannot compute the outer-loop trip count\n");
    return false;
  }

  if (LVL.hasUncountableEarlyExit()) {
    if (!Opts.enable_early_exit_vectorization) {
      reportVectorizationFailure("Auto-vectorization of loops with uncountable "
                                 "early exit is not enabled",
                                 "UncountableEarlyExitLoopsDisabled", ORE, L);
      return false;
    }
    if (LVL.hasUncountableExitWithSideEffects() &&
        !Opts.enable_early_exit_vectorization_with_side_effects) {
      reportVectorizationFailure("Auto-vectorization of loops with uncountable "
                                 "early exit and side effects is not enabled",
                                 "UncountableEarlyExitSideEffectLoopsDisabled",
                                 ORE, L);
      return false;
    }
  }

  InterleavedAccessInfo IAI(PSE, L, DT, LI, LVL.getLAI(), OptForSize);
  // If an override option has been passed in for interleaved accesses, use it.
  bool UseInterleaved =
      IsInnerLoop && valueOr(Opts.enable_interleaved_mem_accesses,
                             TTI->enableInterleavedAccessVectorization());

  // Analyze interleaved memory accesses.
  if (UseInterleaved) {
    IAI.analyzeInterleaving(useMaskedInterleavedAccesses(Opts, *TTI));
    // If the loop exits from a block other than the latch, the scalar
    // iteration reserved for the exit may leave the loop before reaching the
    // grouped accesses.
    if (L->getExitingBlock() != L->getLoopLatch() &&
        !LVL.hasUncountableEarlyExit())
      IAI.invalidateGroupsRequiringScalarEpilogue();
  }

  if (LVL.hasUncountableEarlyExit()) {
    BasicBlock *LoopLatch = L->getLoopLatch();
    if (IAI.requiresScalarEpilogue() ||
        any_of(LVL.getCountableExitingBlocks(), not_equal_to(LoopLatch))) {
      reportVectorizationFailure("Auto-vectorization of early exit loops "
                                 "requiring a scalar epilogue is unsupported",
                                 "UncountableEarlyExitUnsupported", ORE, L);
      return false;
    }
  }

  EpilogueLowering SEL =
      getEpilogueLowering(Opts, Hints, OptForSize, TTI, TLI, LVL, &IAI);

  // Check the loop for a trip count threshold: vectorize loops with a tiny trip
  // count by optimizing for size, to minimize overheads.
  auto ExpectedTC = getSmallBestKnownTC(Opts, PSE, L);
  if (ExpectedTC && ExpectedTC->isFixed() &&
      ExpectedTC->getFixedValue() < Opts.vectorizer_min_trip_count) {
    LLVM_DEBUG(dbgs() << "LV: Found a loop with a very small trip count. "
                      << "This loop is worth vectorizing only if no scalar "
                      << "epilogue is required.");
    if (Hints.getForce() == LoopVectorizeHints::FK_Enabled)
      LLVM_DEBUG(dbgs() << " But vectorizing was explicitly forced.\n");
    else {
      LLVM_DEBUG(dbgs() << "\n");
      // For loops with very small trip counts, require that no scalar epilogue
      // is needed. Tail-folded loops are still allowed since they avoid
      // epilogues, unless the trip count is below the target's minimum for
      // tail-folding. In that case the tail cannot be folded, so the loop
      // should be treated like any other low trip count loop.
      // TODO: Remove the check for CM_EpilogueNotAllowedOptSize here. The
      // EpilogueLowering enum currently conflates several pieces of
      // information:
      //   * Whether a scalar epilogue is permitted
      //   * Whether tail folding is preferred or required
      //   * Whether optimizing for code size
      // Overwriting it here can drop OptForSize, breaking the
      // runtimeChecksRequired() bail-out in computeMaxVF. Split
      // EpilogueLowering into separate fields instead.
      if (SEL != CM_EpilogueNotAllowedOptSize &&
          (SEL != CM_EpilogueNotNeededFoldTail ||
           ExpectedTC->getFixedValue() <=
               TTI->getMinTripCountTailFoldingThreshold()))
        SEL = CM_EpilogueNotAllowedLowTripLoop;
    }
  }

  // Check the function attributes to see if implicit floats or vectors are
  // allowed.
  if (F->hasFnAttribute(Attribute::NoImplicitFloat)) {
    reportVectorizationFailure(
        "Can't vectorize when the NoImplicitFloat attribute is used",
        "loop not vectorized due to NoImplicitFloat attribute",
        "NoImplicitFloat", ORE, L);
    Hints.emitRemarkWithHints();
    return false;
  }

  // Check if the target supports potentially unsafe FP vectorization.
  // FIXME: Add a check for the type of safety issue (denormal, signaling)
  // for the target we're vectorizing for, to make sure none of the
  // additional fp-math flags can help.
  if (Hints.isPotentiallyUnsafe() &&
      TTI->isFPVectorizationPotentiallyUnsafe()) {
    reportVectorizationFailure(
        "Potentially unsafe FP op prevents vectorization",
        "loop not vectorized due to unsafe FP support.", "UnsafeFP", ORE, L);
    Hints.emitRemarkWithHints();
    return false;
  }

  // If the flag is set, use that instead and override the TTI behaviour.
  bool AllowOrderedReductions =
      valueOr(Opts.force_ordered_reductions, TTI->enableOrderedReductions());
  if (!LVL.canVectorizeFPMath(AllowOrderedReductions)) {
    ORE->emit([&]() {
      auto *ExactFPMathInst = Requirements.getExactFPInst();
      return OptimizationRemarkAnalysisFPCommute(DEBUG_TYPE, "CantReorderFPOps",
                                                 ExactFPMathInst->getDebugLoc(),
                                                 ExactFPMathInst->getParent())
             << "loop not vectorized: cannot prove it is safe to reorder "
                "floating-point operations";
    });
    LLVM_DEBUG(dbgs() << "LV: loop not vectorized: cannot prove it is safe to "
                         "reorder floating-point operations\n");
    Hints.emitRemarkWithHints();
    return false;
  }

  // Use the cost model.
  VFSelectionContext Config(Opts, *TTI, &LVL, L, *F, PSE, DB, ORE, &Hints,
                            OptForSize);
  // Use the planner for vectorization.
  LoopVectorizationPlanner LVP(
      L, LI, DT, TLI, *TTI, &LVL,
      std::make_unique<LoopVectorizationCostModel>(
          SEL, L, PSE, LI, &LVL, *TTI, TLI, AC, ORE, GetBFI, F, IAI, Config),
      Config, PSE, ORE, GetBPI);

  // Get user vectorization factor and interleave count.
  ElementCount UserVF = Hints.getWidth();
  unsigned UserIC = Hints.getInterleave();
  // Outer loops don't have LoopAccessInfo, so skip the safety check and reset
  // UserIC (interleaving is not supported for outer loops).
  if (!IsInnerLoop)
    UserIC = 0;
  else if (UserIC > 1 && !LVL.isSafeForAnyVectorWidth())
    UserIC = 1;

  // Plan how to best vectorize.
  LVP.plan(UserVF, UserIC);
  auto [VF, BestPlanPtr] = LVP.computeBestVF();
  // A scalar plan with deferred loads is only valid for costing. Also keep
  // these early-exit loops single-part, including when interleaving is forced.
  if (LVP.hasDeferredByteTableLoads() && (VF.Width.isScalar() || UserIC > 1))
    return false;
  unsigned IC = 1;

  // For VPlan build stress testing of outer loops, bail after plan
  // construction.
  if (!IsInnerLoop && Opts.vplan_build_outerloop_stress_test)
    return false;

  if (IsInnerLoop && ORE->allowExtraAnalysis(LV_NAME))
    LVP.emitInvalidCostRemarks(ORE);

  assert((IsInnerLoop || !LVP.getCostModel().maskPartialAliasing()) &&
         "Did not expect to alias-mask outer loop");

  GeneratedRTChecks Checks(Opts, PSE, DT, LI, TTI, Config.CostKind,
                           LVP.getCostModel().maskPartialAliasing());
  if (LVP.hasPlanWithVF(VF.Width)) {
    // Select the interleave count. Outer loops are not interleaved.
    if (IsInnerLoop)
      IC = LVP.selectInterleaveCount(*BestPlanPtr, VF.Width, VF.Cost);

    unsigned SelectedIC = UserIC > 0 ? UserIC : IC;
    //  Optimistically generate runtime checks if they are needed. Drop them if
    //  they turn out to not be profitable.
    if (VF.Width.isVector() || SelectedIC > 1) {
      Checks.create(L, LVL.getLAI(), PSE.getPredicate(), VF.Width, SelectedIC,
                    *ORE);

      // Bail out early if either the SCEV or memory runtime checks are known to
      // fail. In that case, the vector loop would never execute.
      using namespace llvm::PatternMatch;
      if ((Checks.getSCEVChecks().first &&
           match(Checks.getSCEVChecks().first, m_One())) ||
          (Checks.getMemRuntimeChecks().first &&
           match(Checks.getMemRuntimeChecks().first, m_One()))) {
        reportVectorizationFailure(
            "runtime checks are known to fail, so we will never enter the "
            "vector loop",
            "RuntimeChecksNeverEnterVectorLoop", ORE, L);
        return false;
      }
    }

    // Check if it is profitable to vectorize with runtime checks.
    bool ForceVectorization =
        Hints.getForce() == LoopVectorizeHints::FK_Enabled;
    assert((IsInnerLoop || ForceVectorization) &&
           "Outer loops must be forced to vectorize");
    VPCostContext CostCtx(*TLI, *BestPlanPtr, LVP.getCostModel(), Config,
                          /*ReusePrintingSlotTracker=*/true);
    if (!ForceVectorization &&
        !isOutsideLoopWorkProfitable(Checks, VF, L, PSE, CostCtx, *BestPlanPtr,
                                     SEL, Config.getVScaleForTuning())) {
      ORE->emit([&]() {
        return OptimizationRemarkAnalysisAliasing(
                   DEBUG_TYPE, "CantReorderMemOps", L->getStartLoc(),
                   L->getHeader())
               << "loop not vectorized: cannot prove it is safe to reorder "
                  "memory operations";
      });
      LLVM_DEBUG(dbgs() << "LV: Too many memory checks needed.\n");
      Hints.emitRemarkWithHints();
      return false;
    }
  }

  // Identify the diagnostic messages that should be produced.
  std::pair<StringRef, std::string> VecDiagMsg, IntDiagMsg;
  bool VectorizeLoop = true, InterleaveLoop = true;
  if (VF.Width.isScalar()) {
    if (LVP.hasVectorPlan()) {
      LLVM_DEBUG(
          dbgs() << "LV: Vectorization is possible but not beneficial.\n");
      VecDiagMsg = {
          "VectorizationNotBeneficial",
          "the cost-model indicates that vectorization is not beneficial"};
    } else {
      LLVM_DEBUG(dbgs() << "LV: Vectorization is not possible. Failed to "
                           "create any vector VPlans.\n");
      VecDiagMsg = {"VectorizationNotPossible",
                    "vectorization is not possible"};
    }
    VectorizeLoop = false;
  }

  if (UserIC == 1 && Hints.getInterleave() > 1) {
    assert(!LVL.isSafeForAnyVectorWidth() &&
           "UserIC should only be ignored due to unsafe dependencies");
    LLVM_DEBUG(dbgs() << "LV: Ignoring user-specified interleave count.\n");
    IntDiagMsg = {"InterleavingUnsafe",
                  "Ignoring user-specified interleave count due to possibly "
                  "unsafe dependencies in the loop."};
    InterleaveLoop = false;
  } else if (!LVP.hasPlanWithVF(VF.Width) && UserIC > 1) {
    // Tell the user interleaving was avoided up-front, despite being explicitly
    // requested.
    LLVM_DEBUG(dbgs() << "LV: Ignoring UserIC, because vectorization and "
                         "interleaving should be avoided up front\n");
    IntDiagMsg = {"InterleavingAvoided",
                  "Ignoring UserIC, because interleaving was avoided up front"};
    InterleaveLoop = false;
  } else if (IC == 1 && UserIC <= 1) {
    // Tell the user interleaving is not beneficial.
    if (LVP.hasAPlan()) {
      LLVM_DEBUG(dbgs() << "LV: Interleaving is not beneficial.\n");
      IntDiagMsg = {
          "InterleavingNotBeneficial",
          "the cost-model indicates that interleaving is not beneficial"};
      if (UserIC == 1) {
        IntDiagMsg.first = "InterleavingNotBeneficialAndDisabled";
        IntDiagMsg.second +=
            " and is explicitly disabled or interleave count is set to 1";
      }
    } else {
      LLVM_DEBUG(dbgs() << "LV: Interleaving is not possible. Failed to create"
                        << " any vplans\n");
      IntDiagMsg = {"InterleavingNotPossible", "interleaving is not possible"};
    }
    InterleaveLoop = false;
  } else if (IC > 1 && UserIC == 1) {
    // Tell the user interleaving is beneficial, but it explicitly disabled.
    LLVM_DEBUG(dbgs() << "LV: Interleaving is beneficial but is explicitly "
                         "disabled.\n");
    IntDiagMsg = {"InterleavingBeneficialButDisabled",
                  "the cost-model indicates that interleaving is beneficial "
                  "but is explicitly disabled or interleave count is set to 1"};
    InterleaveLoop = false;
  }

  // If there is a histogram in the loop, do not just interleave without
  // vectorizing. The order of operations will be incorrect without the
  // histogram intrinsics, which are only used for recipes with VF > 1.
  if (!VectorizeLoop && InterleaveLoop && LVL.hasHistograms()) {
    LLVM_DEBUG(dbgs() << "LV: Not interleaving without vectorization due "
                      << "to histogram operations.\n");
    IntDiagMsg = {
        "HistogramPreventsScalarInterleaving",
        "Unable to interleave without vectorization due to constraints on "
        "the order of histogram operations"};
    InterleaveLoop = false;
  }

  // Override IC if user provided an interleave count.
  IC = UserIC > 0 ? UserIC : IC;

  if (LVP.getCostModel().maskPartialAliasing()) {
    LLVM_DEBUG(
        dbgs()
        << "LV: Not interleaving due to partial aliasing vectorization.\n");
    IntDiagMsg = {
        "PartialAliasingVectorization",
        "Unable to interleave due to partial aliasing vectorization."};
    InterleaveLoop = false;
    IC = 1;
  }

  if (InterleaveLoop && LVL.hasConditionalInductions()) {
    LLVM_DEBUG(
        dbgs() << "LV: Not interleaving due to conditional inductions.\n");
    IntDiagMsg = {"ConditionalInductionsPreventInterleaving",
                  "Unable to interleave due to conditional inductions."};
    InterleaveLoop = false;
    IC = 1;
  }

  // Emit diagnostic messages, if any.
  if (!VectorizeLoop && !InterleaveLoop) {
    // Do not vectorize or interleaving the loop.
    ORE->emit([&]() {
      return OptimizationRemarkMissed(LV_NAME, VecDiagMsg.first,
                                      L->getStartLoc(), L->getHeader())
             << VecDiagMsg.second;
    });
    ORE->emit([&]() {
      return OptimizationRemarkMissed(LV_NAME, IntDiagMsg.first,
                                      L->getStartLoc(), L->getHeader())
             << IntDiagMsg.second;
    });
    return false;
  }

  if (!VectorizeLoop && InterleaveLoop) {
    LLVM_DEBUG(dbgs() << "LV: Interleave Count is " << IC << '\n');
    ORE->emit([&]() {
      return OptimizationRemarkAnalysis(LV_NAME, VecDiagMsg.first,
                                        L->getStartLoc(), L->getHeader())
             << VecDiagMsg.second;
    });
  } else if (VectorizeLoop && !InterleaveLoop) {
    LLVM_DEBUG(dbgs() << "LV: Found a vectorizable loop (" << VF.Width
                      << ") in " << L->getLocStr() << '\n');
    ORE->emit([&]() {
      return OptimizationRemarkAnalysis(LV_NAME, IntDiagMsg.first,
                                        L->getStartLoc(), L->getHeader())
             << IntDiagMsg.second;
    });
  } else if (VectorizeLoop && InterleaveLoop) {
    LLVM_DEBUG(dbgs() << "LV: Found a vectorizable loop (" << VF.Width
                      << ") in " << L->getLocStr() << '\n');
    LLVM_DEBUG(dbgs() << "LV: Interleave Count is " << IC << '\n');
  }

  // Report the vectorization decision.
  if (VF.Width.isScalar()) {
    using namespace ore;
    assert(IC > 1);
    ORE->emit([&]() {
      return OptimizationRemark(LV_NAME, "Interleaved", L->getStartLoc(),
                                L->getHeader())
             << "interleaved loop (interleaved count: "
             << NV("InterleaveCount", IC) << ")";
    });
  } else {
    // Report the vectorization decision.
    reportVectorization(ORE, L, VF.Width, IC);
  }
  if (ORE->allowExtraAnalysis(LV_NAME))
    checkMixedPrecision(L, ORE);

  // If we decided that it is *legal* to interleave or vectorize the loop, then
  // do it.

  // Whether a scalar epilogue may be created is decided by the epilogue
  // lowering policy.
  // TODO: Also move check to be based on VPlan.
  bool ScalarEpilogueAllowed = LVP.getCostModel().isEpilogueAllowed();

  VPlan &BestPlan = *BestPlanPtr;
  // Consider vectorizing the epilogue too if it's profitable.
  std::unique_ptr<VPlan> EpiPlan =
      LVP.selectBestEpiloguePlan(BestPlan, VF.Width, IC, ScalarEpilogueAllowed);

  std::optional<TinyByteCount> TinyCount;
  if (EpiPlan && VF.Width == FullByteCountVF && IC == 1 &&
      EpiPlan->getSingleVF() == ElementCount::getFixed(4) &&
      LVP.getCostModel().usesEfficientByteCount() && !Checks.hasChecks() &&
      !UserVF.isVector() && !UserIC)
    TinyCount = TinyByteCount::get(*L, LVL);
  if (TinyCount)
    TinyCount->CanUnrollRemainder &=
        BestPlan.getEffectiveVF(VF.Width) == VF.Width &&
        EpiPlan->getEffectiveVF(EpiPlan->getSingleVF()) == EpiPlan->getSingleVF() &&
        !BestPlan.requiresScalarEpilogue() && !EpiPlan->requiresScalarEpilogue() &&
        !BestPlan.hasTailFolded() && !EpiPlan->hasTailFolded();

  // Destroy the cost model before executing any plan, so that code generation
  // cannot rely on cost-modeling decisions.
  LVP.clearCostModel();

  bool HasBranchWeights =
      hasBranchWeightMD(*L->getLoopLatch()->getTerminator());
  if (EpiPlan) {
    VPlan &BestEpiPlan = *EpiPlan;
    VPlan &BestMainPlan = BestPlan;
    ElementCount EpilogueVF = BestEpiPlan.getSingleVF();

    // The first pass vectorizes the main loop and creates a scalar epilogue
    // to be vectorized by executing the plan (potentially with a different
    // factor) again shortly afterwards.
    BestEpiPlan.getMiddleBlock()->setName("vec.epilog.middle.block");
    BestEpiPlan.getVectorPreheader()->setName("vec.epilog.ph");
    MainPlanResumeMarkers Markers = preparePlanForMainVectorLoop(BestMainPlan);

    // Add minimum iteration check for the epilogue plan, followed by runtime
    // checks for the main plan.
    LVP.addMinimumIterationCheck(BestMainPlan, BestEpiPlan, EpilogueVF,
                                 /*UF=*/1, ElementCount::getFixed(0));
    LVP.attachRuntimeChecks(BestMainPlan, Checks, VF.Width, IC,
                            HasBranchWeights);
    RUN_VPLAN_PASS(VPlanTransforms::addIterationCountCheckBlock, BestMainPlan,
                   VF.Width, IC, BestMainPlan.requiresScalarEpilogue(), L,
                   HasBranchWeights ? MinItersBypassWeights : nullptr,
                   L->getLoopPredecessor()->getTerminator()->getDebugLoc(),
                   PSE);

    LLVM_DEBUG({
      dbgs() << "Create Skeleton for epilogue vectorized loop (first pass)\n"
             << "Main Loop VF:" << VF.Width << ", Main Loop UF:" << IC
             << ", Epilogue Loop VF:" << EpilogueVF << ", Epilogue Loop UF:1\n";
    });
    // Keep track of the iteration count check of the main vector loop.
    VPBasicBlock *MainBlocks[] = {cast<VPBasicBlock>(
        BestMainPlan.getVectorPreheader()->getSinglePredecessor())};
    auto ExpandedSCEVs = LVP.executePlan(
        VF.Width, IC, BestMainPlan, Checks.hasChecks(),
        LoopVectorizationPlanner::EpilogueVectorizationKind::MainLoop,
        MainBlocks);
    VPBasicBlock *MainCheck = MainBlocks[0];
    ++LoopsVectorized;
    DEBUG_WITH_TYPE(VerboseDebug, {
      dbgs() << "intermediate fn:\n" << *L->getHeader()->getParent() << "\n";
    });

    BasicBlock *EntryBB =
        cast<VPIRBasicBlock>(BestMainPlan.getEntry())->getIRBasicBlock();
    EntryBB->setName("iter.check");
    cast<VPIRBasicBlock>(BestMainPlan.getScalarPreheader())
        ->getIRBasicBlock()
        ->setName("vec.epilog.iter.check");

    // Second pass vectorizes the epilogue and adjusts the control flow
    // edges from the first pass.
    preparePlanForEpilogueVectorLoop(BestMainPlan, BestEpiPlan, ExpandedSCEVs,
                                     VF.Width, IC, EpilogueVF, Config,
                                     *PSE.getSE(), Markers, MainCheck);
    RUN_VPLAN_PASS(VPlanTransforms::simplifyLiveInsWithSCEV, BestEpiPlan, PSE);
    LLVM_DEBUG({
      dbgs() << "Create Skeleton for epilogue vectorized loop (second pass)\n"
             << "Epilogue Loop VF:" << EpilogueVF << ", Epilogue Loop UF:1\n";
    });
    LVP.executePlan(
        EpilogueVF, /*BestUF=*/1, BestEpiPlan, Checks.hasChecks(),
        LoopVectorizationPlanner::EpilogueVectorizationKind::Epilogue);
    if (TinyCount)
      TinyCount->redirectBypass(*L, *EntryBB, *DT, *PSE.getSE(), *LI,
                                *TTI, Config.CostKind);
    DEBUG_WITH_TYPE(VerboseDebug, {
      dbgs() << "final fn:\n" << *EntryBB->getParent() << "\n";
    });
    ++LoopsEpilogueVectorized;
  } else {
    LVP.addMinimumIterationCheck(BestPlan, BestPlan,
                                 BestPlan.getEffectiveVF(VF.Width), IC,
                                 VF.MinProfitableTripCount);
    LVP.attachRuntimeChecks(BestPlan, Checks, VF.Width, IC, HasBranchWeights);

    if (!IsInnerLoop)
      LLVM_DEBUG(dbgs() << "Vectorizing outer loop in \"" << F->getName()
                        << "\"\n");
    LVP.executePlan(VF.Width, IC, BestPlan, Checks.hasChecks());
    ++LoopsVectorized;
  }

#ifdef EXPENSIVE_CHECKS
  assert(DT->verify(DominatorTree::VerificationLevel::Fast) &&
         "DT not preserved correctly");
#endif

  return true;
}

LoopVectorizeResult LoopVectorizePass::runImpl(Function &F) {
  CFGChanged = false;

  // Don't attempt if
  // 1. the target claims to have no vector registers, and
  // 2. interleaving won't help ILP.
  //
  // The second condition is necessary because, even if the target has no
  // vector registers, loop vectorization may still enable scalar
  // interleaving.
  if (!TTI->getNumberOfRegisters(TTI->getRegisterClassForType(true)) &&
      (TTI->getMaxInterleaveFactor(ElementCount::getFixed(1), false) < 2 ||
       TTI->getMaxInterleaveFactor(ElementCount::getFixed(1), true) < 2))
    return LoopVectorizeResult(false, false);

  bool Changed = false;

  // The vectorizer requires loops to be in simplified form.
  // Since simplification may add new inner loops, it has to run before the
  // legality and profitability checks. This means running the loop vectorizer
  // will simplify all loops, regardless of whether anything end up being
  // vectorized.
  for (const auto &L : *LI)
    Changed |= CFGChanged |= simplifyLoop(L, DT, LI, SE, AC, nullptr,
                                          false /* PreserveLCSSA */, TTI);

  // Build up a worklist of inner-loops to vectorize. This is necessary as
  // the act of vectorizing or partially unrolling a loop creates new loops
  // and can invalidate iterators across the loops.
  SmallVector<Loop *, 8> Worklist;

  const VectorizeOptions &Opts = getVectorizeOptions(F);
  for (Loop *L : *LI)
    collectSupportedLoops(Opts, *L, LI, ORE, Worklist);

  LoopsAnalyzed += Worklist.size();

  // Now walk the identified inner loops.
  while (!Worklist.empty()) {
    Loop *L = Worklist.pop_back_val();

    // For the inner loops we actually process, form LCSSA to simplify the
    // transform.
    Changed |= formLCSSARecursively(*L, *DT, LI, SE);

    Changed |= CFGChanged |= processLoop(L);

    if (Changed) {
      LAIs->clear();

#ifndef NDEBUG
      if (VerifySCEV)
        SE->verify();
#endif
    }
  }

  // Verify once per function rather than once per processed loop, which would
  // make the pass quadratic in the number of loops.
  assert((!Changed || DT->verify(DominatorTree::VerificationLevel::Fast)) &&
         "DT not preserved correctly");
  assert((!Changed || !verifyFunction(F, &dbgs())) &&
         "Invalid IR produced by LoopVectorize");

  // Process each loop nest in the function.
  return LoopVectorizeResult(Changed, CFGChanged);
}

PreservedAnalyses LoopVectorizePass::run(Function &F,
                                         FunctionAnalysisManager &AM) {
  LI = &AM.getResult<LoopAnalysis>(F);
  // There are no loops in the function. Return before computing other
  // expensive analyses.
  if (LI->empty())
    return PreservedAnalyses::all();
  SE = &AM.getResult<ScalarEvolutionAnalysis>(F);
  TTI = &AM.getResult<TargetIRAnalysis>(F);
  DT = &AM.getResult<DominatorTreeAnalysis>(F);
  TLI = &AM.getResult<TargetLibraryAnalysis>(F);
  AC = &AM.getResult<AssumptionAnalysis>(F);
  DB = &AM.getResult<DemandedBitsAnalysis>(F);
  ORE = &AM.getResult<OptimizationRemarkEmitterAnalysis>(F);
  LAIs = &AM.getResult<LoopAccessAnalysis>(F);
  AA = &AM.getResult<AAManager>(F);

  auto &MAMProxy = AM.getResult<ModuleAnalysisManagerFunctionProxy>(F);
  PSI = MAMProxy.getCachedResult<ProfileSummaryAnalysis>(*F.getParent());
  // CycleInfo cached by an earlier pass is invalidated when the CFG changes.
  // Both BlockFrequencyAnalysis and BranchProbabilityAnalysis depend on it, so
  // drop the stale result before either is (re-)computed.
  auto ClearStaleCycleInfo = [this, &AM, &F] {
    if (CFGChanged && AM.getCachedResult<CycleAnalysis>(F))
      AM.clearAnalysis<CycleAnalysis>(F);
  };
  GetBFI = [&AM, &F, ClearStaleCycleInfo]() -> BlockFrequencyInfo & {
    ClearStaleCycleInfo();
    return AM.getResult<BlockFrequencyAnalysis>(F);
  };
  GetBPI = [&AM, &F, ClearStaleCycleInfo]() -> const BranchProbabilityInfo & {
    ClearStaleCycleInfo();
    return AM.getResult<BranchProbabilityAnalysis>(F);
  };
  LoopVectorizeResult Result = runImpl(F);
  if (!Result.MadeAnyChange)
    return PreservedAnalyses::all();
  PreservedAnalyses PA;

  if (isAssignmentTrackingEnabled(*F.getParent())) {
    for (auto &BB : F)
      RemoveRedundantDbgInstrs(&BB);
  }

  PA.preserve<LoopAnalysis>();
  PA.preserve<DominatorTreeAnalysis>();
  PA.preserve<ScalarEvolutionAnalysis>();
  PA.preserve<LoopAccessAnalysis>();

  if (Result.MadeCFGChange) {
    // Making CFG changes likely means a loop got vectorized. Indicate that
    // extra simplification passes should be run.
    // TODO: MadeCFGChanges is not a prefect proxy. Extra passes should only
    // be run if runtime checks have been added.
    AM.getResult<ShouldRunExtraVectorPasses>(F);
    PA.preserve<ShouldRunExtraVectorPasses>();
  } else {
    PA.preserveSet<CFGAnalyses>();
  }
  return PA;
}

void LoopVectorizePass::printPipeline(
    raw_ostream &OS, function_ref<StringRef(StringRef)> MapClassName2PassName) {
  static_cast<PassInfoMixin<LoopVectorizePass> *>(this)->printPipeline(
      OS, MapClassName2PassName);

  OS << '<';
  OS << (InterleaveOnlyWhenForced ? "" : "no-") << "interleave-forced-only;";
  OS << (VectorizeOnlyWhenForced ? "" : "no-") << "vectorize-forced-only;";
  OS << '>';
}
