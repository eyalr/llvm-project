#include "llvm/IR/Dominators.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/MDBuilder.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Transforms/Utils/SSAUpdaterBulk.h"
#include <fstream>
#include <map>
using namespace llvm;
namespace {
struct Dispatch : OptionalPassInfoMixin<Dispatch> {
  static BasicBlock *target(Instruction *T, uint64_t V) {
    if (auto *S = dyn_cast<SwitchInst>(T)) {
      for (auto C : S->cases())
        if (C.getCaseValue()->equalsInt(V))
          return C.getCaseSuccessor();
      return nullptr;
    }
    auto *L = cast<LoadInst>(cast<IndirectBrInst>(T)->getAddress());
    auto *G = cast<GetElementPtrInst>(L->getPointerOperand());
    auto *A = cast<GlobalVariable>(G->getPointerOperand());
    if (V >= cast<ArrayType>(A->getValueType())->getNumElements())
      return nullptr;
    auto *B = dyn_cast_or_null<BlockAddress>(
        A->getInitializer()->getAggregateElement(unsigned(V)));
    if (!B || B->getFunction() != T->getFunction())
      return nullptr;
    for (auto *D : successors(T->getParent()))
      if (D == B->getBasicBlock())
        return D;
    return nullptr;
  }
  bool runSite(BasicBlock *H, bool Train) {
    Instruction *T = H->getTerminator(), *Cut = T;
    Value *Op = nullptr;
    if (auto *S = dyn_cast<SwitchInst>(T))
      Op = S->getCondition();
    else if (auto *IB = dyn_cast<IndirectBrInst>(T)) {
      auto *L = dyn_cast<LoadInst>(IB->getAddress());
      if (!L || !L->isSimple() || L->getNextNode() != T)
        return false;
      auto *G = dyn_cast<GetElementPtrInst>(L->getPointerOperand());
      if (!G || !G->hasOneUse() || !L->hasOneUse() || G->getNextNode() != L ||
          G->getNumIndices() != 1 || !G->isInBounds())
        return false;
      auto *A = dyn_cast<GlobalVariable>(G->getPointerOperand());
      if (!A || !A->hasLocalLinkage() || !A->isConstant() ||
          !A->hasInitializer())
        return false;
      auto *AT = dyn_cast<ArrayType>(A->getValueType());
      auto &DL = H->getModule()->getDataLayout();
      if (!AT || AT->getElementType() != L->getType() ||
          !G->getSourceElementType()->isSized() ||
          DL.getTypeAllocSize(G->getSourceElementType()).isScalable() ||
          DL.getTypeAllocSize(G->getSourceElementType()) !=
              DL.getTypeAllocSize(AT->getElementType()))
        return false;
      Cut = G;
      Op = G->getOperand(1);
    } else
      return false;
    if (!Op->getType()->isIntegerTy() ||
        Op->getType()->getIntegerBitWidth() > 64 || pred_size(H) != 2)
      return false;
    BasicBlock *J = nullptr;
    for (auto *P : predecessors(H))
      if (P->getSingleSuccessor() == H && pred_size(P) >= 16)
        J = P;
    if (!J || !isa<UncondBrInst>(J->getTerminator()) || J == H ||
        J->isEHPad() || H->isEHPad())
      return false;
    // On a miss the guard already defines the next iteration's H values.
    // Replaying J is safe only when its old H inputs have been captured
    // by the forwarded J phis. Otherwise a recurrence can advance twice.
    auto FromHeader = [H](Value *V) {
      auto *I = dyn_cast<Instruction>(V);
      return I && I->getParent() == H;
    };

    for (auto &I : *J)
      if (!isa<PHINode>(I) && any_of(I.operands(), FromHeader))
        return false;
    for (auto &I : *J)
      if (!I.isTerminator())
        for (auto *U : I.users())
          if (!isa<Instruction>(U) ||
              (cast<Instruction>(U)->getParent() != J &&
               (!isa<PHINode>(U) || cast<Instruction>(U)->getParent() != H)))
            return false;
    for (auto *BB : {J, H})
      for (auto &I : *BB) {
        if (&I == Cut || I.isTerminator())
          break;
        if (!(isa<PHINode>(I) || isa<BinaryOperator>(I) || isa<CastInst>(I) ||
              isa<GetElementPtrInst>(I) ||
              (isa<LoadInst>(I) && cast<LoadInst>(I).isSimple())))
          return false;
      }
    // Give each incoming edge a stable ID in function order. Reject
    // parallel edges because a predecessor alone would be ambiguous.
    SmallVector<BasicBlock *> Sites;
    for (auto &B : *H->getParent())
      if (llvm::is_contained(successors(&B), J))
        Sites.push_back(&B);
    if (Sites.size() != pred_size(J) || Sites.size() >= 4095)
      return false;
    errs() << H->getParent()->getName() << " sites=" << Sites.size() << "\n";
    if (Train) {
      IRBuilder<> B(T);
      auto *ID =
          PHINode::Create(B.getInt32Ty(), Sites.size(), "from", J->begin());
      for (auto [I, P] : enumerate(Sites))
        ID->addIncoming(B.getInt32(I + 1), P);
      auto *Site = PHINode::Create(B.getInt32Ty(), 2, "site", H->begin());
      for (auto *P : predecessors(H))
        Site->addIncoming(P == J ? (Value *)ID : B.getInt32(0), P);
      auto C = H->getModule()->getOrInsertFunction(
          "__dispatch_count", B.getVoidTy(), B.getInt32Ty(), B.getInt32Ty());
      B.CreateCall(C, {Site, B.CreateZExtOrTrunc(Op, B.getInt32Ty())});
      return true;
    }
    return transform(H, J, Cut, Op, Sites);
  }
  static bool transform(BasicBlock *, BasicBlock *, Instruction *, Value *,
                        ArrayRef<BasicBlock *>);
  PreservedAnalyses run(Module &M, ModuleAnalysisManager &) {
    const char *Fn = getenv("DISPATCH_FN");
    if (Fn)
      if (auto *F = M.getFunction(Fn))
        for (auto &B : *F)
          if (B.getTerminator()->getNumSuccessors() >= 64 &&
              runSite(&B, getenv("DISPATCH_TRAIN") != nullptr))
            return PreservedAnalyses::none();
    return PreservedAnalyses::all();
  }
};
bool Dispatch::transform(BasicBlock *H, BasicBlock *J, Instruction *Cut,
                         Value *Op, ArrayRef<BasicBlock *> Sites) {
  const char *Path = getenv("DISPATCH_PROFILE");
  if (!Path)
    return false;
  std::ifstream In(Path);
  std::map<unsigned, std::map<unsigned, uint64_t>> Data;
  unsigned ID, Code;
  uint64_t N;
  while (In >> ID >> Code >> N)
    if (ID && ID <= Sites.size() && Code < 512)
      Data[ID][Code] = N;
  struct Pair {
    unsigned I, V;
    uint64_t Hits, Total;
    BasicBlock *Dst;
  };
  SmallVector<Pair> Picks;
  Instruction *T = H->getTerminator();
  for (auto &[I, Counts] : Data) {
    uint64_t Sum = 0, Best = 0;
    unsigned Key = 0;
    for (auto [K, C] : Counts) {
      Sum += C;
      if (C > Best) {
        Best = C;
        Key = K;
      }
    }
    BasicBlock *P = Sites[I - 1];
    if (Best < 1000 || double(Best) < 0.90 * Sum || P == H || P == J ||
        !(isa<CondBrInst>(P->getTerminator()) ||
          isa<UncondBrInst>(P->getTerminator())))
      continue;
    if (!isUIntN(Op->getType()->getIntegerBitWidth(), Key))
      continue;
    auto *D = target(T, Key);
    if (!D || D == H || D == J || D->isEHPad())
      continue;
    Picks.push_back({I, Key, Best, Sum, D});
  }
  llvm::stable_sort(
      Picks, [](const Pair &A, const Pair &B) { return A.Hits > B.Hits; });
  unsigned Limit =
      getenv("DISPATCH_LIMIT") ? atoi(getenv("DISPATCH_LIMIT")) : 1;
  unsigned Skip = getenv("DISPATCH_SKIP") ? atoi(getenv("DISPATCH_SKIP")) : 0;
  if (Skip >= Picks.size() || !Limit)
    return false;
  Picks.erase(Picks.begin(), Picks.begin() + Skip);
  Picks.resize(std::min<size_t>({Picks.size(), Limit, Sites.size() - 1}));
  // A header recurrence can feed itself through J without a latch phi
  // (SQLite's VM step count). Capture the old value on each incoming
  // edge so a guard miss cannot count an extra instruction.
  for (auto &Phi : H->phis()) {
    auto *Old = dyn_cast<Instruction>(Phi.getIncomingValueForBlock(J));
    if (!Old || Old->getParent() != H)
      continue;
    auto *Saved = PHINode::Create(Phi.getType(), Sites.size(),
                                 "dispatch.saved", J->begin());
    for (auto *P : Sites)
      Saved->addIncoming(Old, P);
    Phi.setIncomingValueForBlock(J, Saved);
  }
  auto *F = H->getParent();
  auto &C = F->getContext();
  auto *Slow = J;
  SSAUpdaterBulk SSA;
  DenseMap<Instruction *, unsigned> Vars;
  for (auto &I : *H) {
    if (&I == Cut)
      break;
    auto V = SSA.AddVariable("dispatch.state", I.getType());
    Vars[&I] = V;
    SSA.AddAvailableValue(V, H, &I);
  }
  for (auto Pick : Picks) {
    auto *Pred = Sites[Pick.I - 1];
    auto *A = BasicBlock::Create(C, "dispatch.edge", F, H);
    auto *B = BasicBlock::Create(C, "dispatch.guard", F, H);
    DenseMap<Value *, Value *> Map;
    auto lookup = [&](Value *V) -> Value * {
      auto It = Map.find(V);
      return It == Map.end() ? V : It->second;
    };
    auto clone = [&](BasicBlock *Src, BasicBlock *Dest, BasicBlock *From,
                     BasicBlock *Actual) {
      for (auto &I : *Src) {
        if (I.isTerminator() || &I == Cut)
          break;
        if (auto *Phi = dyn_cast<PHINode>(&I)) {
          auto *New = PHINode::Create(I.getType(), 1, "", Dest);
          New->addIncoming(lookup(Phi->getIncomingValueForBlock(From)), Actual);
          Map[&I] = New;
        } else {
          auto *New = I.clone();
          for (Use &U : New->operands())
            U.set(lookup(U.get()));
          New->insertInto(Dest, Dest->end());
          Map[&I] = New;
        }
      }
    };
    // Recreate just enough dispatch state to test the predicted opcode.
    // On a miss re-enter the original join. Splitting the indirect branch
    // away from its header can defeat machine tail duplication.
    clone(J, A, Pred, Pred);
    clone(H, B, J, A);
    for (auto [I, V] : Vars)
      SSA.AddAvailableValue(V, B, Map[I]);
    for (auto &Phi : J->phis()) {
      Phi.replaceIncomingBlockWith(Pred, B);
      Phi.setIncomingValueForBlock(B, Map[&Phi]);
    }
    Pred->getTerminator()->replaceSuccessorWith(J, A);
    IRBuilder<>(A).CreateBr(B);
    IRBuilder<> Builder(B);
    Value *Cond = Builder.CreateICmpEQ(lookup(Op),
                                       ConstantInt::get(Op->getType(), Pick.V));
    for (auto &Phi : Pick.Dst->phis())
      Phi.addIncoming(Phi.getIncomingValueForBlock(H), B);
    uint32_t W = std::min(9999.0, 10000.0 * Pick.Hits / Pick.Total);
    Builder.CreateCondBr(Cond, Pick.Dst, Slow,
                         MDBuilder(C).createBranchWeights(W, 10000 - W));
    errs() << "specialize " << Pick.I << " -> " << Pick.V << " " << Pick.Hits
           << "/" << Pick.Total << "\n";
  }
  // Both the guard and original header now define the handler inputs.
  for (auto [I, V] : Vars)
    for (Use &U : I->uses()) {
      auto *UserI = cast<Instruction>(U.getUser());
      if (UserI->getParent() != H || isa<PHINode>(UserI))
        SSA.AddUse(V, &U);
    }
  DominatorTree DT(*F);
  SSA.RewriteAndOptimizeAllUses(DT);
  return true;
}

} // namespace
extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "Interp", LLVM_VERSION_STRING,
          [](PassBuilder &PB) {
            PB.registerPipelineParsingCallback(
                [](StringRef N, ModulePassManager &PM,
                   ArrayRef<PassBuilder::PipelineElement>) {
                  if (N != "interp-dispatch")
                    return false;
                  PM.addPass(Dispatch());
                  return true;
                });
          }};
}
