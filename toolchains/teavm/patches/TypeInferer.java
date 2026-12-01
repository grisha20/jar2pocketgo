/*
 * Patch over TeaVM 0.14.1 TypeInferer:
 *
 * When a coroutine split point restores an array local via Fiber.popObject(),
 * TypeInferer propagates InferenceType(OBJECT, degree=0) across Phi/NullCheck
 * and previously propagated degree - 1 = -1 through getElement() unconditionally,
 * causing typeOf() (where degree != 0 && degree != 1 returns OBJECT_ARRAY) to
 * emit `TeaVM_Array*` and `TEAVM_GC_ROOT` for primitive int32_t array elements.
 *
 * Fix:
 * 1) In getElement(), honor primitive ArrayElementType directly instead of
 *    inheriting an underflowed degree from the array reference.
 * 2) In typeOf(), treat negative degree as OBJECT rather than OBJECT_ARRAY.
 */
package org.teavm.model.util;

import org.teavm.common.Graph;
import org.teavm.common.GraphBuilder;
import org.teavm.common.IntegerStack;
import org.teavm.model.BasicBlockReader;
import org.teavm.model.FieldReference;
import org.teavm.model.IncomingReader;
import org.teavm.model.MethodDescriptor;
import org.teavm.model.MethodHandle;
import org.teavm.model.MethodReference;
import org.teavm.model.PhiReader;
import org.teavm.model.PrimitiveType;
import org.teavm.model.ProgramReader;
import org.teavm.model.RuntimeConstant;
import org.teavm.model.ValueType;
import org.teavm.model.VariableReader;
import org.teavm.model.instructions.AbstractInstructionReader;
import org.teavm.model.instructions.ArrayElementType;
import org.teavm.model.instructions.BinaryOperation;
import org.teavm.model.instructions.CastIntegerDirection;
import org.teavm.model.instructions.InstructionReader;
import org.teavm.model.instructions.IntegerSubtype;
import org.teavm.model.instructions.InvocationType;
import org.teavm.model.instructions.NumericOperandType;

import java.util.List;

public class TypeInferer {
    private static InferenceKind[] typesByOrdinal = InferenceKind.values();
    InferenceType[] types;
    GraphBuilder builder;
    GraphBuilder arrayElemBuilder;

    public void inferTypes(ProgramReader program, MethodReference method) {
        int varCount = program.variableCount();
        types = new InferenceType[varCount];
        types[0] = new InferenceType(InferenceKind.OBJECT, 0);
        for (int i = 0; i < method.parameterCount(); ++i) {
            ValueType paramType = method.parameterType(i);
            types[i + 1] = convert(paramType);
        }
        builder = new GraphBuilder(varCount);
        arrayElemBuilder = new GraphBuilder(varCount);
        for (int i = 0; i < program.basicBlockCount(); ++i) {
            BasicBlockReader block = program.basicBlockAt(i);
            if (block.getExceptionVariable() != null) {
                types[block.getExceptionVariable().getIndex()] = new InferenceType(InferenceKind.OBJECT, 0);
            }
            block.readAllInstructions(reader);
            for (PhiReader phi : block.readPhis()) {
                for (IncomingReader incoming : phi.readIncomings()) {
                    builder.addEdge(incoming.getValue().getIndex(), phi.getReceiver().getIndex());
                }
            }
        }
        IntegerStack stack = new IntegerStack(varCount * 2);
        Graph graph = builder.build();
        Graph arrayElemGraph = arrayElemBuilder.build();
        for (int i = 0; i < graph.size(); ++i) {
            if (types[i] != null && (graph.outgoingEdgesCount(i) > 0 || arrayElemGraph.outgoingEdgesCount(i) > 0)) {
                stack.push(types[i].kind.ordinal());
                stack.push(types[i].degree);
                stack.push(i);
                types[i] = null;
            }
        }
        while (!stack.isEmpty()) {
            int var = stack.pop();
            int degree = stack.pop();
            InferenceKind kind = typesByOrdinal[stack.pop()];
            if (types[var] != null) {
                continue;
            }
            types[var] = new InferenceType(kind, degree);
            for (int succ : graph.outgoingEdges(var)) {
                if (types[succ] == null) {
                    stack.push(kind.ordinal());
                    stack.push(degree);
                    stack.push(succ);
                }
            }
            for (int succ : arrayElemGraph.outgoingEdges(var)) {
                if (types[succ] == null) {
                    stack.push(kind.ordinal());
                    stack.push(degree - 1);
                    stack.push(succ);
                }
            }
        }
    }

    public VariableType typeOf(int var) {
        InferenceType type = types[var];
        if (type == null || type.degree < 0) {
            return VariableType.OBJECT;
        }
        if (type.degree == 0) {
            switch (type.kind) {
                case BYTE:
                case SHORT:
                case CHAR:
                case INT:
                    return VariableType.INT;
                case LONG:
                    return VariableType.LONG;
                case FLOAT:
                    return VariableType.FLOAT;
                case DOUBLE:
                    return VariableType.DOUBLE;
                default:
                    return VariableType.OBJECT;
            }
        } else if (type.degree == 1) {
            switch (type.kind) {
                case BYTE:
                    return VariableType.BYTE_ARRAY;
                case SHORT:
                    return VariableType.SHORT_ARRAY;
                case CHAR:
                    return VariableType.CHAR_ARRAY;
                case INT:
                    return VariableType.INT_ARRAY;
                case LONG:
                    return VariableType.LONG_ARRAY;
                case FLOAT:
                    return VariableType.FLOAT_ARRAY;
                case DOUBLE:
                    return VariableType.DOUBLE_ARRAY;
                default:
                    return VariableType.OBJECT_ARRAY;
            }
        } else {
            return VariableType.OBJECT_ARRAY;
        }
    }

    InferenceType convert(ValueType type) {
        int degree = 0;
        while (type instanceof ValueType.Array) {
            ++degree;
            type = ((ValueType.Array) type).getItemType();
        }
        if (type instanceof ValueType.Primitive) {
            switch (((ValueType.Primitive) type).getKind()) {
                case BOOLEAN:
                case BYTE:
                    return new InferenceType(InferenceKind.BYTE, degree);
                case SHORT:
                    return new InferenceType(InferenceKind.SHORT, degree);
                case CHARACTER:
                    return new InferenceType(InferenceKind.CHAR, degree);
                case INTEGER:
                    return new InferenceType(InferenceKind.INT, degree);
                case FLOAT:
                    return new InferenceType(InferenceKind.FLOAT, degree);
                case DOUBLE:
                    return new InferenceType(InferenceKind.DOUBLE, degree);
                case LONG:
                    return new InferenceType(InferenceKind.LONG, degree);
            }
        }
        return new InferenceType(InferenceKind.OBJECT, degree);
    }

    InferenceKind convert(NumericOperandType type) {
        switch (type) {
            case INT:
                return InferenceKind.INT;
            case LONG:
                return InferenceKind.LONG;
            case FLOAT:
                return InferenceKind.FLOAT;
            case DOUBLE:
                return InferenceKind.DOUBLE;
            default:
                throw new AssertionError();
        }
    }

    InstructionReader reader = new AbstractInstructionReader() {
        @Override
        public void integerConstant(VariableReader receiver, int value) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.INT, 0);
        }

        @Override
        public void longConstant(VariableReader receiver, long value) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.LONG, 0);
        }

        @Override
        public void floatConstant(VariableReader receiver, float value) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.FLOAT, 0);
        }

        @Override
        public void doubleConstant(VariableReader receiver, double value) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.DOUBLE, 0);
        }

        @Override
        public void stringConstant(VariableReader receiver, String value) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.OBJECT, 0);
        }

        @Override
        public void classConstant(VariableReader receiver, ValueType value) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.OBJECT, 0);
        }

        @Override
        public void binary(BinaryOperation op, VariableReader receiver, VariableReader first, VariableReader second,
                NumericOperandType type) {
            switch (op) {
                case COMPARE_LESS:
                case COMPARE_GREATER:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.INT, 0);
                    break;
                default:
                    types[receiver.getIndex()] = new InferenceType(convert(type), 0);
                    break;
            }
        }

        @Override
        public void negate(VariableReader receiver, VariableReader operand, NumericOperandType type) {
            types[receiver.getIndex()] = new InferenceType(convert(type), 0);
        }

        @Override
        public void assign(VariableReader receiver, VariableReader assignee) {
            builder.addEdge(assignee.getIndex(), receiver.getIndex());
        }

        @Override
        public void cast(VariableReader receiver, VariableReader value, ValueType targetType, boolean weak) {
            types[receiver.getIndex()] = convert(targetType);
        }

        @Override
        public void cast(VariableReader receiver, VariableReader value, NumericOperandType sourceType,
                NumericOperandType targetType) {
            types[receiver.getIndex()] = new InferenceType(convert(targetType), 0);
        }

        @Override
        public void cast(VariableReader receiver, VariableReader value, IntegerSubtype type,
                CastIntegerDirection targetType) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.BYTE, 0);
        }

        @Override
        public void arrayLength(VariableReader receiver, VariableReader array) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.INT, 0);
        }

        @Override
        public void cloneArray(VariableReader receiver, VariableReader array) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.OBJECT, 0);
        }

        @Override
        public void createArray(VariableReader receiver, ValueType itemType, VariableReader size) {
            types[receiver.getIndex()] = convert(ValueType.arrayOf(itemType));
        }

        @Override
        public void createArray(VariableReader receiver, ValueType itemType, List<? extends VariableReader> dimensions) {
            types[receiver.getIndex()] = convert(itemType);
        }

        @Override
        public void create(VariableReader receiver, String type) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.OBJECT, 0);
        }

        @Override
        public void getField(VariableReader receiver, VariableReader instance, FieldReference field, ValueType type) {
            types[receiver.getIndex()] = convert(type);
        }

        @Override
        public void unwrapArray(VariableReader receiver, VariableReader array, ArrayElementType elementType) {
            builder.addEdge(array.getIndex(), receiver.getIndex());
        }

        @Override
        public void getElement(VariableReader receiver, VariableReader array, VariableReader index,
                ArrayElementType type) {
            switch (type) {
                case BYTE:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.BYTE, 0);
                    break;
                case SHORT:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.SHORT, 0);
                    break;
                case CHAR:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.CHAR, 0);
                    break;
                case INT:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.INT, 0);
                    break;
                case LONG:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.LONG, 0);
                    break;
                case FLOAT:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.FLOAT, 0);
                    break;
                case DOUBLE:
                    types[receiver.getIndex()] = new InferenceType(InferenceKind.DOUBLE, 0);
                    break;
                default:
                    arrayElemBuilder.addEdge(array.getIndex(), receiver.getIndex());
                    break;
            }
        }

        @Override
        public void invoke(VariableReader receiver, VariableReader instance, MethodReference method,
                List<? extends VariableReader> arguments, InvocationType type) {
            if (receiver != null) {
                types[receiver.getIndex()] = convert(method.getReturnType());
            }
        }

        @Override
        public void invokeDynamic(VariableReader receiver, VariableReader instance, MethodDescriptor method,
                List<? extends VariableReader> arguments, MethodHandle bootstrapMethod,
                List<RuntimeConstant> bootstrapArguments) {
            if (receiver != null) {
                types[receiver.getIndex()] = convert(method.getResultType());
            }
        }

        @Override
        public void isInstance(VariableReader receiver, VariableReader value, ValueType type) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.BYTE, 0);
        }

        @Override
        public void nullCheck(VariableReader receiver, VariableReader value) {
            builder.addEdge(value.getIndex(), receiver.getIndex());
        }

        @Override
        public void boundCheck(VariableReader receiver, VariableReader array, VariableReader index, boolean lower) {
            types[receiver.getIndex()] = new InferenceType(InferenceKind.INT, 0);
        }
    };

    enum InferenceKind {
        BYTE,
        SHORT,
        CHAR,
        INT,
        LONG,
        FLOAT,
        DOUBLE,
        OBJECT
    }

    static class InferenceType {
        final InferenceKind kind;
        final int degree;

        InferenceType(InferenceKind kind, int degree) {
            this.kind = kind;
            this.degree = degree;
        }
    }
}
