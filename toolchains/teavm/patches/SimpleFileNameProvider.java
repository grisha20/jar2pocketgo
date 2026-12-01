/*
 * Patch over TeaVM 0.14.1 SimpleFileNameProvider:
 *
 * On case-insensitive filesystems (Windows NTFS), ProGuard-obfuscated JARs that
 * define both `A.class` and `a.class` (or any package/class name differing only
 * in ASCII case) cause `classes/A.c` and `classes/a.c` (and their .h headers)
 * to overwrite each other on disk while `all.c` #includes both.
 *
 * Fix: escape uppercase ASCII 'A'..'Z' as `@u` + lowercase letter, making all
 * generated C/H filenames strictly lowercase and bijective with Java names.
 */
package org.teavm.backend.c.generate;

import org.teavm.model.PrimitiveType;
import org.teavm.model.ValueType;

public class SimpleFileNameProvider implements FileNameProvider {
    @Override
    public String fileName(String className) {
        StringBuilder sb = new StringBuilder("classes/");
        escape(className, sb);
        return sb.toString();
    }

    @Override
    public String fileName(ValueType type) {
        StringBuilder sb = new StringBuilder();
        fileNameRec(type, sb);
        return sb.toString();
    }

    private static void fileNameRec(ValueType type, StringBuilder sb) {
        if (type instanceof ValueType.Object) {
            sb.append("classes/");
            escape(((ValueType.Object) type).getClassName(), sb);
        } else if (type instanceof ValueType.Array) {
            sb.append("arrays/");
            fileNameRec(((ValueType.Array) type).getItemType(), sb);
        } else if (type instanceof ValueType.Primitive) {
            sb.append("primitives/");
            switch (((ValueType.Primitive) type).getKind()) {
                case BOOLEAN:
                    sb.append("boolean");
                    break;
                case BYTE:
                    sb.append("byte");
                    break;
                case SHORT:
                    sb.append("short");
                    break;
                case CHARACTER:
                    sb.append("char");
                    break;
                case INTEGER:
                    sb.append("int");
                    break;
                case LONG:
                    sb.append("long");
                    break;
                case FLOAT:
                    sb.append("float");
                    break;
                case DOUBLE:
                    sb.append("double");
                    break;
            }
        } else if (type == ValueType.VOID) {
            sb.append("primitives/void");
        }
    }

    @Override
    public String escapeName(String name) {
        StringBuilder sb = new StringBuilder();
        escape(name, sb);
        return sb.toString();
    }

    private static void escape(String s, StringBuilder sb) {
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '.':
                    sb.append('/');
                    break;
                case '@':
                    sb.append("@@");
                    break;
                case '/':
                    sb.append("@s");
                    break;
                case '\\':
                    sb.append("@b");
                    break;
                case ':':
                    sb.append("@c");
                    break;
                case ';':
                    sb.append("@e");
                    break;
                case '*':
                    sb.append("@m");
                    break;
                case '"':
                    sb.append("@q");
                    break;
                case '<':
                    sb.append("@l");
                    break;
                case '>':
                    sb.append("@g");
                    break;
                case '|':
                    sb.append("@p");
                    break;
                case '$':
                    sb.append("@d");
                    break;
                default:
                    if (c >= 'A' && c <= 'Z') {
                        sb.append("@u").append((char) (c - 'A' + 'a'));
                    } else {
                        sb.append(c);
                    }
                    break;
            }
        }
    }
}
