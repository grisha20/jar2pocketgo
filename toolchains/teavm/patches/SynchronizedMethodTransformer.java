package org.teavm.backend.c.transform;

import org.teavm.model.BasicBlock;
import org.teavm.model.ClassHolder;
import org.teavm.model.ClassHolderTransformer;
import org.teavm.model.ClassHolderTransformerContext;
import org.teavm.model.ElementModifier;
import org.teavm.model.Instruction;
import org.teavm.model.MethodHolder;
import org.teavm.model.Program;
import org.teavm.model.TryCatchBlock;
import org.teavm.model.ValueType;
import org.teavm.model.Variable;
import org.teavm.model.instructions.ClassConstantInstruction;
import org.teavm.model.instructions.ExitInstruction;
import org.teavm.model.instructions.JumpInstruction;
import org.teavm.model.instructions.MonitorEnterInstruction;
import org.teavm.model.instructions.MonitorExitInstruction;
import org.teavm.model.instructions.RaiseInstruction;
import org.teavm.model.util.BasicBlockSplitter;

/**
 * TeaVM 0.14.1's C backend omits MonitorEnter/MonitorExit for methods declared
 * with the ACC_SYNCHRONIZED modifier, which breaks wait()/notify() with
 * IllegalMonitorStateException. Lower ACC_SYNCHRONIZED into explicit
 * MonitorEnter + Exit/catch-all MonitorExit blocks before optimization.
 */
public class SynchronizedMethodTransformer implements ClassHolderTransformer {
    @Override
    public void transformClass(ClassHolder cls, ClassHolderTransformerContext context) {
        String name = cls.getName();
        if (name.startsWith("org.teavm.") || name.equals("java.lang.Object") || name.equals("java.lang.Thread")) {
            return;
        }
        for (MethodHolder method : cls.getMethods()) {
            if (!method.getModifiers().contains(ElementModifier.SYNCHRONIZED)) {
                continue;
            }
            Program program = method.getProgram();
            if (program == null || program.basicBlockCount() == 0) {
                continue;
            }
            lowerSynchronizedMethod(cls.getName(), method, program);
        }
    }

    private static void lowerSynchronizedMethod(String className, MethodHolder method, Program program) {
        boolean isStatic = method.getModifiers().contains(ElementModifier.STATIC);
        method.getModifiers().remove(ElementModifier.SYNCHRONIZED);

        BasicBlock entry = program.basicBlockAt(0);
        BasicBlockSplitter splitter = new BasicBlockSplitter(program);
        BasicBlock bodyStart = splitter.split(entry, null);
        entry.getTryCatchBlocks().clear();

        Variable monVar;
        if (isStatic) {
            monVar = program.createVariable();
            ClassConstantInstruction classConst = new ClassConstantInstruction();
            classConst.setConstant(ValueType.object(className));
            classConst.setReceiver(monVar);
            entry.add(classConst);
        } else {
            monVar = program.variableAt(0);
        }

        MonitorEnterInstruction enterMon = new MonitorEnterInstruction();
        enterMon.setObjectRef(monVar);
        entry.add(enterMon);

        JumpInstruction jumpBody = new JumpInstruction();
        jumpBody.setTarget(bodyStart);
        entry.add(jumpBody);

        splitter.fixProgram();

        int bodyCount = program.basicBlockCount();
        BasicBlock catchBlock = program.createBasicBlock();
        Variable exVar = program.createVariable();
        catchBlock.setExceptionVariable(exVar);

        MonitorExitInstruction catchExit = new MonitorExitInstruction();
        catchExit.setObjectRef(monVar);
        catchBlock.add(catchExit);

        RaiseInstruction rethrow = new RaiseInstruction();
        rethrow.setException(exVar);
        catchBlock.add(rethrow);

        for (int i = 1; i < bodyCount; i++) {
            BasicBlock block = program.basicBlockAt(i);
            Instruction last = block.getLastInstruction();
            if (last instanceof ExitInstruction) {
                MonitorExitInstruction normalExit = new MonitorExitInstruction();
                normalExit.setObjectRef(monVar);
                last.insertPrevious(normalExit);
            }
            if (!hasCatchAll(block)) {
                TryCatchBlock tc = new TryCatchBlock();
                tc.setExceptionType(null);
                tc.setHandler(catchBlock);
                block.getTryCatchBlocks().add(tc);
            }
        }
    }

    private static boolean hasCatchAll(BasicBlock block) {
        for (TryCatchBlock tc : block.getTryCatchBlocks()) {
            if (tc.getExceptionType() == null) {
                return true;
            }
        }
        return false;
    }
}
