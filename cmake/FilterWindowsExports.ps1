param(
  [Parameter(Mandatory = $true)]
  [string]$InputDef,

  [Parameter(Mandatory = $true)]
  [string]$OutputDef
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# MSVC PE/COFF DLLs allow at most 65,535 exported symbols. CMake's unfiltered
# __create_def exports every external symbol from object files, including tens
# of thousands of std::, winrt::, ABI::, WRL, lambda, and CRT/Win32 inline
# symbols. Filter by the symbol's owning namespace via dbghelp.dll so huxerui::
# (including huxerui::detail:: and their RTTI, vftables, and local-static
# guards) stays exported while external/TU-private instantiations are dropped.
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace HuxerUIBuild {
  public static class WindowsExportsFilter {
    private const uint UndnameNameOnly = 0x1000;
    private const int MaxCoffExports = 65535;

    [DllImport("dbghelp.dll", CharSet = CharSet.Ansi, SetLastError = true)]
    private static extern uint UnDecorateSymbolName(
        string name,
        StringBuilder outputString,
        int maxStringLength,
        uint flags
    );

    private static bool IsHuxerUIOwned(string demangled) {
      if (demangled.IndexOf("<lambda_", StringComparison.Ordinal) >= 0 ||
          demangled.IndexOf("`anonymous namespace'", StringComparison.Ordinal) >= 0) {
        return false;
      }
      string normalized = demangled;
      if (normalized.StartsWith("enum ", StringComparison.Ordinal)) {
        normalized = normalized.Substring(5);
      } else if (normalized.StartsWith("class ", StringComparison.Ordinal)) {
        normalized = normalized.Substring(6);
      } else if (normalized.StartsWith("struct ", StringComparison.Ordinal)) {
        normalized = normalized.Substring(7);
      } else if (normalized.StartsWith("union ", StringComparison.Ordinal)) {
        normalized = normalized.Substring(6);
      }
      return normalized.StartsWith("huxerui::", StringComparison.Ordinal) ||
             normalized.StartsWith("`huxerui::", StringComparison.Ordinal);
    }

    public static int Filter(string inputPath, string outputPath) {
      if (!File.Exists(inputPath)) {
        throw new FileNotFoundException("HuxerUI raw Windows export file not found: " + inputPath);
      }
      var buffer = new StringBuilder(16384);
      var kept = new List<string>(8192);
      kept.Add("EXPORTS");

      using (var reader = new StreamReader(inputPath, new UTF8Encoding(false))) {
        string line;
        while ((line = reader.ReadLine()) != null) {
          string trimmed = line.Trim();
          if (trimmed.Length == 0 || trimmed.Equals("EXPORTS", StringComparison.Ordinal)) {
            continue;
          }
          int split = trimmed.IndexOfAny(new[] { ' ', '\t' });
          string symbol = split >= 0 ? trimmed.Substring(0, split) : trimmed;
          if (!symbol.StartsWith("?", StringComparison.Ordinal)) {
            continue;
          }
          buffer.Clear();
          uint length = UnDecorateSymbolName(symbol, buffer, buffer.Capacity, UndnameNameOnly);
          if (length == 0) {
            continue;
          }
          if (IsHuxerUIOwned(buffer.ToString())) {
            kept.Add("\t" + trimmed);
          }
        }
      }

      int exportedCount = kept.Count - 1;
      if (exportedCount == 0) {
        throw new InvalidOperationException("HuxerUI Windows export filter produced zero exported symbols from " + inputPath);
      }
      if (exportedCount > MaxCoffExports) {
        throw new InvalidOperationException(
            "HuxerUI Windows export table exceeds PE/COFF 65535 limit (" + exportedCount + " symbols)"
        );
      }

      string outputDir = Path.GetDirectoryName(Path.GetFullPath(outputPath));
      if (!string.IsNullOrEmpty(outputDir)) {
        Directory.CreateDirectory(outputDir);
      }
      File.WriteAllLines(outputPath, kept, new UTF8Encoding(false));
      return exportedCount;
    }
  }
}
'@

$count = [HuxerUIBuild.WindowsExportsFilter]::Filter($InputDef, $OutputDef)
if ($count -le 0) {
  throw "HuxerUI Windows export filter failed to write $OutputDef"
}
