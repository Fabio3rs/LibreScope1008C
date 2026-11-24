// Ghidra Headless Script: Export Functions, Strings, and Call References for LibreScope1008C
//@category LibreScope1008C
//@author LibreScope Team

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.Set;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Program;

public class ExportFunctionsAndXrefs extends GhidraScript {

    @Override
    public void run() throws Exception {
        Program prog = currentProgram;
        String progName = prog.getName();
        File outDir = new File(prog.getExecutablePath()).getParentFile();
        if (outDir == null) {
            outDir = new File(".");
        }
        File outFile = new File(outDir, progName + "_ghidra_export.json");
        println("[LibreScope] Analisando programa: " + progName);
        println("[LibreScope] Destino do relatório: " + outFile.getAbsolutePath());

        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(prog);

        try (PrintWriter writer = new PrintWriter(new FileWriter(outFile))) {
            writer.println("{");
            writer.println("  \"program\": \"" + escapeJson(progName) + "\",");
            writer.println("  \"sha256\": \"" + escapeJson(prog.getExecutableSHA256()) + "\",");
            writer.println("  \"image_base\": \"" + prog.getImageBase().toString() + "\",");
            writer.println("  \"functions\": [");

            FunctionIterator funcs = prog.getFunctionManager().getFunctions(true);
            boolean firstFunc = true;
            int count = 0;

            while (funcs.hasNext() && !monitor.isCancelled()) {
                Function f = funcs.next();
                String name = f.getName();
                Address entry = f.getEntryPoint();

                if (!firstFunc) {
                    writer.println(",");
                }
                firstFunc = false;

                writer.println("    {");
                writer.println("      \"name\": \"" + escapeJson(name) + "\",");
                writer.println("      \"entry\": \"" + entry.toString() + "\",");
                writer.println("      \"size\": " + f.getBody().getNumAddresses() + ",");

                // Chamadores (Callers)
                writer.print("      \"callers\": [");
                Set<Function> callers = f.getCallingFunctions(monitor);
                boolean firstCaller = true;
                for (Function caller : callers) {
                    if (!firstCaller) writer.print(", ");
                    firstCaller = false;
                    writer.print("\"" + escapeJson(caller.getName()) + "\"");
                }
                writer.println("],");

                // Chamados (Callees)
                writer.print("      \"callees\": [");
                Set<Function> callees = f.getCalledFunctions(monitor);
                boolean firstCallee = true;
                for (Function callee : callees) {
                    if (!firstCallee) writer.print(", ");
                    firstCallee = false;
                    writer.print("\"" + escapeJson(callee.getName()) + "\"");
                }
                writer.println("]");

                writer.print("    }");
                count++;
            }

            writer.println();
            writer.println("  ],");
            writer.println("  \"total_functions\": " + count);
            writer.println("}");
        } finally {
            decomp.dispose();
        }

        println("[LibreScope] Concluído. Total de funções exportadas: " + prog.getFunctionManager().getFunctionCount());
    }

    private String escapeJson(String s) {
        if (s == null) return "";
        return s.replace("\\", "\\\\")
                .replace("\"", "\\\"")
                .replace("\n", "\\n")
                .replace("\r", "\\r")
                .replace("\t", "\\t");
    }
}
