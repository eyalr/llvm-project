//===- X86FixupSetCC.cpp - fix zero-extension of setcc and movbe ----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines a pass that fixes zero-extension of setcc patterns and
// movbe patterns.
// X86 setcc instructions are modeled to have no input arguments, and a single
// GR8 output argument. This is consistent with other similar instructions
// (e.g. movb), but means it is impossible to directly generate a setcc into
// the lower GR8 of a specified GR32.
// This means that ISel must select (zext (setcc)) into something like
// seta %al; movzbl %al, %eax.
// Unfortunately, this can cause a stall due to the partial register write
// performed by the setcc. Instead, we can use:
// xor %eax, %eax; seta %al
// This both avoids the stall, and encodes shorter.
//
// Furthurmore, we can use:
// setzua %al
// if feature zero-upper is available. It's faster than the xor+setcc sequence.
// When r16-r31 is used, it even encodes shorter.
//
// The same applies to a 16-bit MOVBE load, which also writes only the low
// part of its destination:
// movbew (%rdi), %ax; movzwl %ax, %eax
// becomes
// xorl %eax, %eax; movbew (%rdi), %ax
// If EFLAGS is live at the load, the xor goes before the instruction that
// defines EFLAGS, as for setcc.
//===----------------------------------------------------------------------===//

#include "X86.h"
#include "X86InstrInfo.h"
#include "X86Subtarget.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/Analysis/ProfileSummaryInfo.h"
#include "llvm/CodeGen/LazyMachineBlockFrequencyInfo.h"
#include "llvm/CodeGen/MachineBlockFrequencyInfo.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/CodeGen/RegisterClassInfo.h"
#include "llvm/CodeGen/TargetSchedule.h"
#include "llvm/Support/MathExtras.h"

using namespace llvm;

#define DEBUG_TYPE "x86-fixup-setcc"

STATISTIC(NumSubstZexts, "Number of setcc + zext pairs substituted");
STATISTIC(NumSubstMovbeZexts, "Number of movbe + zext pairs substituted");

namespace {
class X86FixupSetCCLegacy : public MachineFunctionPass {
public:
  static char ID;

  X86FixupSetCCLegacy() : MachineFunctionPass(ID) {}

  StringRef getPassName() const override { return "X86 Fixup SetCC"; }

  bool runOnMachineFunction(MachineFunction &MF) override;

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<ProfileSummaryInfoWrapperPass>();
    AU.addRequired<LazyMachineBlockFrequencyInfoPass>();
    AU.addPreserved<MachineRegisterClassInfoWrapperPass>();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
};
} // end anonymous namespace

char X86FixupSetCCLegacy::ID = 0;

INITIALIZE_PASS(X86FixupSetCCLegacy, DEBUG_TYPE, DEBUG_TYPE, false, false)

FunctionPass *llvm::createX86FixupSetCCLegacyPass() {
  return new X86FixupSetCCLegacy();
}

static bool fixupSetCC(MachineFunction &MF) {
  bool Changed = false;
  MachineRegisterInfo *MRI = &MF.getRegInfo();
  const X86Subtarget *ST = &MF.getSubtarget<X86Subtarget>();
  const X86InstrInfo *TII = ST->getInstrInfo();

  SmallVector<MachineInstr*, 4> ToErase;

  for (auto &MBB : MF) {
    MachineInstr *FlagsDefMI = nullptr;
    for (auto &MI : MBB) {
      // Remember the most recent preceding eflags defining instruction.
      if (MI.definesRegister(X86::EFLAGS, /*TRI=*/nullptr))
        FlagsDefMI = &MI;

      // Find a setcc/setzucc (if ZU is enabled) that is used by a zext.
      // This doesn't have to be the only use, the transformation is safe
      // regardless.
      if (MI.getOpcode() != X86::SETCCr && MI.getOpcode() != X86::SETZUCCr)
        continue;

      MachineInstr *ZExt = nullptr;
      Register Reg0 = MI.getOperand(0).getReg();
      for (auto &Use : MRI->use_instructions(Reg0))
        if (Use.getOpcode() == X86::MOVZX32rr8)
          ZExt = &Use;

      if (!ZExt)
        continue;

      if (!FlagsDefMI)
        continue;

      // When ZU is available and not disabled by tuning, we rewrite to
      // setzucc, which doesn't clobber eflags; otherwise we insert a MOV32r0
      // (which does clobber eflags) before FlagsDefMI.
      bool UseSetZUCC = ST->hasZU() && !ST->preferLegacySetCC();

      // We'd like to put something that clobbers eflags directly before
      // FlagsDefMI. This can't hurt anything after FlagsDefMI, because
      // it, itself, by definition, clobbers eflags. But it may happen that
      // FlagsDefMI also *uses* eflags, in which case the transformation is
      // invalid.
      if (!UseSetZUCC &&
          FlagsDefMI->readsRegister(X86::EFLAGS, /*TRI=*/nullptr))
        continue;

      // On 32-bit, we need to be careful to force an ABCD register.
      const TargetRegisterClass *RC =
          ST->is64Bit() ? &X86::GR32RegClass : &X86::GR32_ABCDRegClass;
      if (!MRI->constrainRegClass(ZExt->getOperand(0).getReg(), RC)) {
        // If we cannot constrain the register, we would need an additional copy
        // and are better off keeping the MOVZX32rr8 we have now.
        continue;
      }

      ++NumSubstZexts;
      Changed = true;

      // X86 setcc/setzucc only takes an output GR8, so fake a GR32 input by
      // inserting the setcc/setzucc result into the low byte of the zeroed
      // register.
      Register ZeroReg = MRI->createVirtualRegister(RC);
      if (UseSetZUCC) {
        MI.setDesc(TII->get(X86::SETZUCCr));
        BuildMI(*ZExt->getParent(), ZExt, ZExt->getDebugLoc(),
                TII->get(TargetOpcode::IMPLICIT_DEF), ZeroReg);
      } else {
        // Initialize a register with 0. This must go before the eflags def
        BuildMI(MBB, FlagsDefMI, MI.getDebugLoc(), TII->get(X86::MOV32r0),
                ZeroReg)
            .setOperandDead(1);
      }

      BuildMI(*ZExt->getParent(), ZExt, ZExt->getDebugLoc(),
              TII->get(X86::INSERT_SUBREG), ZExt->getOperand(0).getReg())
          .addReg(ZeroReg)
          .addReg(Reg0)
          .addImm(X86::sub_8bit);

      // Redirect the debug-instr-number to the setcc.
      if (unsigned InstrNum = ZExt->peekDebugInstrNum())
        MF.makeDebugValueSubstitution({InstrNum, 0},
                                      {MI.getDebugInstrNum(), 0});

      ToErase.push_back(ZExt);
    }
  }

  for (auto &I : ToErase)
    I->eraseFromParent();

  return Changed;
}

// Experimental profiles use the machine block number from the same build.
// Require at least 1024 samples and 5% slow observations at the fork.
static cl::list<std::string> LoadLatency(
    "x86-load-latency", cl::Hidden,
    cl::desc("Measured indirect access: function:block:samples:slow"));

static bool isSlowFork(const MachineBasicBlock &MBB) {
  for (StringRef Record : LoadLatency) {
    auto [Name, Fields] = Record.split(':');
    if (Name != MBB.getParent()->getName())
      continue;
    unsigned Block, Samples, Slow;
    if (Fields.consumeInteger(10, Block) || !Fields.consume_front(":") ||
        Fields.consumeInteger(10, Samples) || !Fields.consume_front(":") ||
        Fields.getAsInteger(10, Slow))
      continue;
    if (Block == unsigned(MBB.getNumber()) && Samples >= 1024 &&
        Slow <= Samples && uint64_t(Slow) * 20 >= Samples)
      return true;
  }
  return false;
}

static bool readsAddress(MachineBasicBlock *From, MachineBasicBlock *To,
                         Register Addr) {
  if (To->empty() && To->pred_size() == 1 && To->succ_size() == 1) {
    From = To;
    To = *To->succ_begin();
  }
  auto It = To->getFirstNonPHI();
  if (It == To->end() || (It->getOpcode() != X86::CMP8mi &&
                          It->getOpcode() != X86::MOVZX32rm8) ||
      !It->hasOneMemOperand() || It->hasOrderedMemoryRef() ||
      (*It->memoperands_begin())->getAddrSpace())
    return false;
  unsigned Base = It->getOpcode() == X86::CMP8mi ? 0 : 1;
  if (!It->getOperand(Base).isReg() || It->getOperand(Base + 2).getReg() ||
      !It->getOperand(Base + 3).isImm() || It->getOperand(Base + 3).getImm() ||
      It->getOperand(Base + 4).getReg())
    return false;
  Register Ptr = It->getOperand(Base).getReg();
  for (MachineInstr &Phi : To->phis()) {
    if (Phi.getOperand(0).getReg() != Ptr)
      continue;
    for (unsigned I = 1; I + 1 < Phi.getNumOperands(); I += 2)
      if (Phi.getOperand(I + 1).getMBB() == From)
        return Phi.getOperand(I).getReg() == Addr &&
               !Phi.getOperand(I).isUndef() && !Phi.getOperand(I).getSubReg();
  }
  return false;
}

static bool isIndirectFork(MachineInstr &MI, MachineRegisterInfo &MRI) {
  auto *BB = MI.getParent();
  if (BB->succ_size() != 2 || MI.isBundled() ||
      !MI.getOperand(0).getReg().isVirtual())
    return false;
  auto *Ext = MI.getPrevNode();
  if (!Ext || Ext->getOpcode() != TargetOpcode::SUBREG_TO_REG ||
      Ext->getOperand(0).getReg() != MI.getOperand(2).getReg())
    return false;
  auto *Mask = Ext->getPrevNode();
  if (!Mask || Mask->getOpcode() != X86::AND32rr ||
      Mask->getOperand(0).getReg() != Ext->getOperand(1).getReg())
    return false;
  Register Limit = Mask->getOperand(2).getReg();
  MachineInstr *Def = Limit.isVirtual() ? MRI.getVRegDef(Limit) : nullptr;
  if (!Def || Def->getParent() == BB)
    return false;
  for (MachineBasicBlock *Succ : BB->successors())
    if (!readsAddress(BB, Succ, MI.getOperand(0).getReg()))
      return false;
  return true;
}

static bool isSimpleByteLoad(const MachineInstr &MI) {
  if (MI.getOpcode() != X86::MOVZX32rm8 || MI.getNumOperands() != 6 ||
      MI.isBundled() || !MI.hasOneMemOperand())
    return false;
  const MachineMemOperand *MMO = *MI.memoperands_begin();
  return MMO->isLoad() && !MMO->isStore() && !MMO->isAtomic() &&
         !MMO->isVolatile() && !MMO->isNonTemporal() && !MMO->getAddrSpace() &&
         MMO->getSize() == LocationSize::precise(1);
}

// Fold only contiguous instructions. No memory dependence analysis or
// movement across another operation is needed. Match either
//   load A, shift A, load B, combine
// or
//   load A, load B, shift A/B, combine.
// The shifted and unshifted bytes are disjoint, so ADD, OR and XOR agree.
static bool tryFoldBytePair(MachineInstr &MI, const X86Subtarget &ST,
                            function_ref<bool()> IsHot) {
  switch (MI.getOpcode()) {
  default:
    return false;
  case X86::ADD32rr_DB:
  case X86::ADD32rr:
  case X86::OR32rr:
  case X86::XOR32rr:
    break;
  }
  MachineInstr *B = MI.getPrevNode();
  if (!B || (B->getOpcode() != X86::MOVZX32rm8 &&
             B->getOpcode() != X86::SHL32ri))
    return false;
  MachineInstr *Shift = B->getPrevNode();
  MachineInstr *A = Shift ? Shift->getPrevNode() : nullptr;
  if (B->getOpcode() == X86::SHL32ri)
    std::swap(B, Shift);
  if (!A || Shift->getOpcode() != X86::SHL32ri || MI.isBundled() ||
      Shift->isBundled() || MI.getNumOperands() != 4 ||
      Shift->getNumOperands() != 4 || !Shift->getOperand(2).isImm() ||
      Shift->getOperand(2).getImm() != 8 ||
      !MI.registerDefIsDead(X86::EFLAGS, nullptr) ||
      !Shift->registerDefIsDead(X86::EFLAGS, nullptr) ||
      !isSimpleByteLoad(*A) || !isSimpleByteLoad(*B))
    return false;

  // Require identical base, scale, index and segment and adjacent literal
  // displacements. Exclude physical address registers and segment overrides.
  for (unsigned I : {1u, 2u, 3u, 5u}) {
    const auto &Op = A->getOperand(I);
    if (!Op.isIdenticalTo(B->getOperand(I)))
      return false;
    if (I != 2 && (!Op.isReg() || Op.getSubReg() || Op.isUndef() ||
                   B->getOperand(I).isUndef() ||
                   (Op.getReg() && !Op.getReg().isVirtual())))
      return false;
  }
  if (!A->getOperand(1).getReg() || A->getOperand(5).getReg() ||
      !A->getOperand(4).isImm() || !B->getOperand(4).isImm() ||
      !isInt<32>(A->getOperand(4).getImm()) ||
      B->getOperand(4).getImm() != A->getOperand(4).getImm() + 1 ||
      !isInt<32>(B->getOperand(4).getImm()))
    return false;

  auto &MF = *MI.getMF();
  auto &MRI = MF.getRegInfo();
  for (auto *Def : {A, B, Shift, &MI}) {
    const auto &Dst = Def->getOperand(0);
    if (!Dst.getReg().isVirtual() || Dst.getSubReg() ||
        !MRI.hasOneNonDBGUse(Dst.getReg()))
      return false;
  }
  Register First = A->getOperand(0).getReg();
  Register Second = B->getOperand(0).getReg();
  Register Shifted = Shift->getOperand(0).getReg();
  Register Dst = MI.getOperand(0).getReg();
  auto Uses = [](const MachineOperand &MO, Register R) {
    return MO.isReg() && !MO.getSubReg() && !MO.isUndef() && MO.getReg() == R;
  };
  bool Swap = Uses(Shift->getOperand(1), First);
  if (!Swap && !Uses(Shift->getOperand(1), Second))
    return false;
  Register Other = Swap ? Second : First;
  if (!(Uses(MI.getOperand(1), Shifted) && Uses(MI.getOperand(2), Other)) &&
      !(Uses(MI.getOperand(2), Shifted) && Uses(MI.getOperand(1), Other)))
    return false;

  auto *Mask = MI.getNextNode();
  auto *Ext = Mask ? Mask->getNextNode() : nullptr;
  auto *Add = Ext ? Ext->getNextNode() : nullptr;
  if (!Swap || !Add || Add->getOpcode() != X86::ADD64rr ||
      !isIndirectFork(*Add, MRI) || !Uses(Mask->getOperand(1), Dst) ||
      !Add->getOperand(1).getReg().isVirtual() ||
      Add->getOperand(1).isUndef() || Add->getOperand(2).isUndef() ||
      Add->getOperand(1).getSubReg() || Add->getOperand(2).getSubReg() ||
      !A->getOperand(3).getReg() || !ST.hasMOVBE() ||
      !isSlowFork(*MI.getParent()) || !IsHot())
    return false;

  const X86InstrInfo &TII = *ST.getInstrInfo();
  auto &MBB = *MI.getParent();
  Register Index = Add->getOperand(2).getReg();
  if (!Index.isVirtual() ||
      !MRI.constrainRegClass(Index, &X86::GR64_NOSPRegClass))
    return false;

  // Use a byte-reversing load to pay for the indexed hint.
  Register Word = MRI.createVirtualRegister(&X86::GR16RegClass);
  auto Load = BuildMI(MBB, *A, A->getDebugLoc(), TII.get(X86::MOVBE16rm), Word);
  for (unsigned I = 1; I != 6; ++I)
    Load.add(A->getOperand(I));
  Load.addMemOperand(MF.getMachineMemOperand(
      MachinePointerInfo(), MachineMemOperand::MOLoad, 2, Align(1)));
  BuildMI(MBB, MI, MI.getDebugLoc(), TII.get(X86::MOVZX32rr16), Dst)
      .addReg(Word);

  // Issue the indexed hint independently of the integer add.
  BuildMI(MBB, *Add, Add->getDebugLoc(), TII.get(X86::PREFETCHT0))
      .addReg(Add->getOperand(1).getReg())
      .addImm(1)
      .addReg(Index)
      .addImm(0)
      .addReg(0);
  for (Register Reg : {First, Second, Shifted})
    MRI.markUsesInDebugValueAsUndef(Reg);
  for (auto *Dead : {A, B, Shift, &MI})
    Dead->eraseFromParent();
  return true;
}

static bool fixupMovbeZExt(
    MachineFunction &MF, ProfileSummaryInfo *PSI,
    function_ref<MachineBlockFrequencyInfo &()> GetBFI) {
  bool Changed = false;
  MachineRegisterInfo *MRI = &MF.getRegInfo();
  const X86Subtarget *ST = &MF.getSubtarget<X86Subtarget>();
  const X86InstrInfo *TII = ST->getInstrInfo();
  const TargetRegisterInfo *TRI = ST->getRegisterInfo();

  SmallVector<MachineInstr *, 4> ToErase;

  const bool FoldPairs = !LoadLatency.empty() && PSI && PSI->hasProfileSummary() &&
                         ST->is64Bit() &&
                         MRI->isSSA() && !MF.getFunction().hasOptSize();
  for (auto &MBB : MF) {
    for (auto &MI : llvm::make_early_inc_range(MBB)) {
      if (FoldPairs && tryFoldBytePair(MI, *ST, [&] {
            return PSI->isHotBlock(&MBB, &GetBFI());
          })) {
        Changed = true;
        continue;
      }
      if (MI.getOpcode() != X86::MOVZX32rr16)
        continue;

      // Look for a zero-extension whose source is a 16-bit MOVBE load
      // (legacy or EVEX encoded).
      Register SrcReg = MI.getOperand(1).getReg();
      if (!SrcReg.isVirtual())
        continue;
      MachineInstr *MovbeInstruction = MRI->getVRegDef(SrcReg);
      if (!MovbeInstruction ||
          (MovbeInstruction->getOpcode() != X86::MOVBE16rm &&
           MovbeInstruction->getOpcode() != X86::MOVBE16rm_EVEX))
        continue;

      MachineBasicBlock *MovbeMBB = MovbeInstruction->getParent();
      MachineInstr *InsertBefore = nullptr;
      MachineBasicBlock::LivenessQueryResult Liveness =
          MovbeMBB->computeRegisterLiveness(TRI, X86::EFLAGS, MovbeInstruction);
      if (Liveness == MachineBasicBlock::LQR_Dead) {
        InsertBefore = MovbeInstruction;
      } else {
        // EFLAGS may be live at the load, or its liveness is unknown. Walk back
        // to the instruction that defines EFLAGS; if it does not read EFLAGS,
        // put the xor right before it, where the flags it clobbers are
        // overwritten at once.
        MachineBasicBlock::iterator I = MovbeInstruction->getIterator();
        while (I != MovbeMBB->begin()) {
          --I;
          if (I->modifiesRegister(X86::EFLAGS, TRI)) {
            // If this instruction also reads EFLAGS (e.g. ADC), give up, like
            // fixupSetCC does; walking further back is possible but rare.
            if (!I->readsRegister(X86::EFLAGS, TRI))
              InsertBefore = &*I;
            break;
          }
        }
      }
      if (!InsertBefore)
        continue;
      Register ZeroReg = MRI->createVirtualRegister(&X86::GR32RegClass);
      BuildMI(*InsertBefore->getParent(), InsertBefore,
              MovbeInstruction->getDebugLoc(), TII->get(X86::MOV32r0), ZeroReg)
          .setOperandDead(1);
      BuildMI(MBB, MI, MI.getDebugLoc(), TII->get(X86::INSERT_SUBREG),
              MI.getOperand(0).getReg())
          .addReg(ZeroReg)
          .addReg(SrcReg)
          .addImm(X86::sub_16bit);
      // Redirect the debug-instr-number to the movbe.
      if (unsigned InstrNum = MI.peekDebugInstrNum())
        MF.makeDebugValueSubstitution(
            {InstrNum, 0}, {MovbeInstruction->getDebugInstrNum(), 0});
      ToErase.push_back(&MI);
      Changed = true;
      ++NumSubstMovbeZexts;
    }
  }
  for (MachineInstr *ZExt : ToErase)
    ZExt->eraseFromParent();

  return Changed;
}

bool X86FixupSetCCLegacy::runOnMachineFunction(MachineFunction &MF) {
  bool Changed = fixupSetCC(MF);
  auto *PSI = &getAnalysis<ProfileSummaryInfoWrapperPass>().getPSI();
  Changed |= fixupMovbeZExt(MF, PSI, [&]() -> MachineBlockFrequencyInfo & {
    return getAnalysis<LazyMachineBlockFrequencyInfoPass>().getBFI();
  });
  return Changed;
}

PreservedAnalyses X86FixupSetCCPass::run(MachineFunction &MF,
                                         MachineFunctionAnalysisManager &MFAM) {
  bool Changed = fixupSetCC(MF);
  auto *PSI = MFAM.getResult<ModuleAnalysisManagerMachineFunctionProxy>(MF)
                  .getCachedResult<ProfileSummaryAnalysis>(
                      *MF.getFunction().getParent());
  Changed |= fixupMovbeZExt(MF, PSI, [&]() -> MachineBlockFrequencyInfo & {
    return MFAM.getResult<MachineBlockFrequencyAnalysis>(MF);
  });
  return Changed ? getMachineFunctionPassPreservedAnalyses()
                       .preserveSet<CFGAnalyses>()
                 : PreservedAnalyses::all();
}
