// PS4 PKG Splitter
// Splits a .pkg into <name>_001.pkgpart, <name>_002.pkgpart, ... so the parts can be moved
// to a PS4 one USB-load at a time and joined there by the PKG Merger app in ../ps4-merger
// (or the original github.com/VityaSchel/ps4-app-merge-pkgs). Parts are raw, in-order byte slices.
//
// Builds with the C# 5 compiler that ships with Windows (.NET Framework 4): see build.bat.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace Ps4PkgSplitter
{
    sealed class Part
    {
        public int Number;
        public long Offset;
        public long Length;
        public string FileName;
    }

    sealed class Chunk
    {
        public byte[] Buffer;
        public int Count;
    }

    sealed class Plan
    {
        public string SourcePath;
        public long SourceSize;
        public long PartSize;
        public List<Part> Parts;
    }

    static class Program
    {
        const long MB = 1000L * 1000L;
        const long DefaultPartMB = 14000;
        // Reads run on a background thread up to BufferCount chunks ahead of the writes,
        // so the USB stick never waits for the source disk.
        const int BufferSize = 8 * 1024 * 1024;
        const int BufferCount = 4;
        const long Fat32MaxFileSize = 4294967295L;
        const int MaxParts = 999; // the merger expects a 3-digit "_NNN.pkgpart" suffix

        static volatile bool cancelRequested;

        static int Main(string[] args)
        {
            Console.CancelKeyPress += delegate(object sender, ConsoleCancelEventArgs e)
            {
                e.Cancel = true;
                cancelRequested = true;
            };

            bool interactive = args.Length == 0 || (args.Length == 1 && !args[0].StartsWith("-"));
            int code;
            try
            {
                code = interactive ? RunInteractive(args.Length == 1 ? args[0] : null) : RunCommandLine(args);
            }
            catch (OperationCanceledException)
            {
                Console.Error.WriteLine();
                Console.Error.WriteLine("Cancelled. Any unfinished part was deleted.");
                code = 2;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine();
                Console.Error.WriteLine("Error: " + ex.Message);
                code = 1;
            }

            if (interactive)
            {
                Console.WriteLine();
                Console.Write("Press Enter to close...");
                Console.ReadLine();
            }
            return code;
        }

        static void PrintUsage()
        {
            Console.WriteLine("Usage:");
            Console.WriteLine("  PkgSplitter.exe                      interactive mode (or drag a .pkg onto the exe)");
            Console.WriteLine("  PkgSplitter.exe <file.pkg> [options]");
            Console.WriteLine();
            Console.WriteLine("Options:");
            Console.WriteLine("  -s, --size <MB>      part size in MB (1 MB = 1,000,000 bytes), default " + DefaultPartMB);
            Console.WriteLine("  -o, --out <folder>   where to write the parts, default: folder of the .pkg");
            Console.WriteLine("  -p, --parts <list>   only write these parts, e.g. 1  or  2-3  or  1,4 (default: all)");
        }

        static int RunCommandLine(string[] args)
        {
            string source = null, outDir = null, partList = null;
            long partMB = DefaultPartMB;

            for (int i = 0; i < args.Length; i++)
            {
                string a = args[i];
                if (a == "-h" || a == "--help" || a == "/?")
                {
                    PrintUsage();
                    return 0;
                }
                if (a == "-s" || a == "--size" || a == "-c" || a == "--chunk-size")
                    partMB = ParsePartSize(NextValue(args, ref i));
                else if (a == "-o" || a == "--out")
                    outDir = NextValue(args, ref i);
                else if (a == "-p" || a == "--parts")
                    partList = NextValue(args, ref i);
                else if (a.StartsWith("-"))
                    throw new ArgumentException("unknown option " + a + " (use --help)");
                else if (source == null)
                    source = a;
                else
                    throw new ArgumentException("only one input file is allowed");
            }
            if (source == null)
            {
                PrintUsage();
                return 1;
            }

            Plan plan = MakePlan(CleanPath(source), partMB * MB);
            outDir = outDir == null ? Path.GetDirectoryName(plan.SourcePath) : Path.GetFullPath(CleanPath(outDir));
            PrintPlan(plan);
            WriteParts(plan, SelectParts(plan, partList), outDir);
            return 0;
        }

        static int RunInteractive(string droppedFile)
        {
            Console.WriteLine("PS4 PKG Splitter - makes .pkgpart files for the PS4 'PKG merger' app");
            Console.WriteLine();

            string source = droppedFile;
            if (source == null)
            {
                Console.WriteLine("Drag the .pkg file into this window, then press Enter:");
                source = Prompt("> ", null);
            }

            Plan plan = null;
            while (plan == null)
            {
                string sizeText = Prompt("Part size in MB (1 MB = 1,000,000 bytes) [" + DefaultPartMB + "]: ", DefaultPartMB.ToString());
                try
                {
                    plan = MakePlan(CleanPath(source), ParsePartSize(sizeText) * MB);
                }
                catch (ArgumentException ex)
                {
                    Console.WriteLine("  " + ex.Message);
                }
            }

            string defaultOut = Path.GetDirectoryName(plan.SourcePath);
            string outDir = Path.GetFullPath(CleanPath(Prompt(
                "Output folder (e.g. your USB drive E:\\) [" + defaultOut + "]: ", defaultOut)));

            Console.WriteLine();
            PrintPlan(plan);

            var done = new HashSet<int>();
            string defaultSelection = "all";
            bool askFolder = false;
            while (true)
            {
                Console.WriteLine();
                if (askFolder)
                    outDir = Path.GetFullPath(CleanPath(Prompt("Output folder [" + outDir + "]: ", outDir)));
                askFolder = false;
                string answer = Prompt("Which parts to write now? all, or e.g. 1  /  2-3  /  1,4 [" + defaultSelection + "]: ", defaultSelection);
                List<Part> selected;
                try
                {
                    selected = SelectParts(plan, answer);
                }
                catch (ArgumentException ex)
                {
                    Console.WriteLine("  " + ex.Message);
                    continue;
                }

                // A problem with the destination (full USB, unplugged, read-only...) is not fatal:
                // report it and let the user fix it and try again without restarting.
                askFolder = true;
                try
                {
                    OfferToRemoveOldParts(plan, selected, outDir);
                    WriteParts(plan, selected, outDir);
                }
                catch (Exception ex)
                {
                    if (!(ex is IOException || ex is UnauthorizedAccessException))
                        throw;
                    Console.WriteLine();
                    Console.WriteLine("Error: " + ex.Message);
                    Console.WriteLine("Nothing is lost: unfinished parts are deleted. Fix the problem (free some space, plug the USB back in...)");
                    Console.WriteLine("and try again, or choose another output folder.");
                    defaultSelection = answer;
                    continue;
                }
                foreach (Part p in selected)
                    done.Add(p.Number);

                Part next = plan.Parts.Find(delegate(Part p) { return !done.Contains(p.Number); });
                if (next == null)
                {
                    Console.WriteLine();
                    Console.WriteLine("All " + plan.Parts.Count + " parts written.");
                    return 0;
                }

                Console.WriteLine();
                Console.WriteLine("Parts still to write: " + Describe(plan, done) + ".");
                Console.WriteLine("Move the written parts to the PS4, plug the USB back in, then continue.");
                defaultSelection = next.Number.ToString();
                string more = Prompt("Write more parts? (y/n) [y]: ", "y");
                if (!more.StartsWith("y", StringComparison.OrdinalIgnoreCase))
                    return 0;
            }
        }

        static Plan MakePlan(string sourcePath, long partSize)
        {
            var info = new FileInfo(Path.GetFullPath(sourcePath));
            if (!info.Exists)
                throw new ArgumentException("file not found: " + info.FullName);
            if (info.Length == 0)
                throw new ArgumentException("file is empty: " + info.FullName);

            long count = (info.Length + partSize - 1) / partSize;
            if (count > MaxParts)
                throw new ArgumentException("part size too small: would make " + count + " parts, the merger supports at most " + MaxParts);

            string baseName = Path.GetFileNameWithoutExtension(info.Name);
            var plan = new Plan { SourcePath = info.FullName, SourceSize = info.Length, PartSize = partSize, Parts = new List<Part>() };
            for (int n = 1; n <= count; n++)
            {
                long offset = (n - 1) * partSize;
                plan.Parts.Add(new Part
                {
                    Number = n,
                    Offset = offset,
                    Length = Math.Min(partSize, info.Length - offset),
                    FileName = baseName + "_" + n.ToString("000") + ".pkgpart"
                });
            }
            return plan;
        }

        static void PrintPlan(Plan plan)
        {
            Console.WriteLine("Source: " + plan.SourcePath + " (" + FormatSize(plan.SourceSize) + ")");
            Console.WriteLine(plan.Parts.Count + " part(s):");
            foreach (Part p in plan.Parts)
                Console.WriteLine(string.Format("  {0,3}  {1}  {2}", p.Number, p.FileName, FormatSize(p.Length)));
        }

        static List<Part> SelectParts(Plan plan, string list)
        {
            if (string.IsNullOrWhiteSpace(list) || list.Trim().Equals("all", StringComparison.OrdinalIgnoreCase))
                return new List<Part>(plan.Parts);

            int count = plan.Parts.Count;
            var numbers = new SortedSet<int>();
            foreach (string raw in list.Split(','))
            {
                string token = raw.Trim();
                if (token.Length == 0)
                    continue;
                int dash = token.IndexOf('-');
                int from, to;
                bool ok = dash < 0
                    ? int.TryParse(token, out from) & int.TryParse(token, out to)
                    : int.TryParse(token.Substring(0, dash).Trim(), out from) & int.TryParse(token.Substring(dash + 1).Trim(), out to);
                if (!ok || from < 1 || to > count || from > to)
                    throw new ArgumentException("invalid part selection '" + token + "' (parts are numbered 1-" + count + ")");
                for (int n = from; n <= to; n++)
                    numbers.Add(n);
            }
            if (numbers.Count == 0)
                throw new ArgumentException("no parts selected");

            var result = new List<Part>();
            foreach (int n in numbers)
                result.Add(plan.Parts[n - 1]);
            return result;
        }

        static void WriteParts(Plan plan, List<Part> parts, string outDir)
        {
            Directory.CreateDirectory(outDir);
            CheckDestination(parts, outDir);

            var stopwatch = Stopwatch.StartNew();
            var buffers = new byte[BufferCount][];
            for (int i = 0; i < buffers.Length; i++)
                buffers[i] = new byte[BufferSize];
            using (var input = new FileStream(plan.SourcePath, FileMode.Open, FileAccess.Read, FileShare.Read, 4096, FileOptions.SequentialScan))
            {
                foreach (Part part in parts)
                    WritePart(input, part, plan.Parts.Count, Path.Combine(outDir, part.FileName), buffers);
            }
            Console.WriteLine("Done in " + FormatDuration(stopwatch.Elapsed) + ". Parts are in " + outDir);
        }

        // Parts of this same .pkg left in the output folder by an earlier round (e.g. already moved
        // to the PS4 but not deleted from the USB) can be removed to make room, after asking.
        static void OfferToRemoveOldParts(Plan plan, List<Part> selected, string outDir)
        {
            long missing = SpaceShortfall(selected, outDir);
            if (missing <= 0)
                return;

            var writing = new HashSet<int>();
            foreach (Part p in selected)
                writing.Add(p.Number);
            var old = new List<FileInfo>();
            foreach (Part p in plan.Parts)
            {
                var file = new FileInfo(Path.Combine(outDir, p.FileName));
                if (!writing.Contains(p.Number) && file.Exists)
                    old.Add(file);
            }
            if (old.Count == 0)
                return;

            Console.WriteLine();
            Console.WriteLine("Not enough space in " + outDir + " (" + FormatSize(missing) + " short). These parts from earlier are still there:");
            long freed = 0;
            foreach (FileInfo file in old)
            {
                Console.WriteLine("  " + file.Name + "  " + FormatSize(file.Length));
                freed += file.Length;
            }
            Console.WriteLine("Delete them only if you have already copied them to the PS4.");
            if (freed < missing)
                Console.WriteLine("(Deleting them is not enough on its own: " + FormatSize(missing - freed) + " more must be freed.)");
            if (!Prompt("Delete them now? (y/n) [n]: ", "n").StartsWith("y", StringComparison.OrdinalIgnoreCase))
                return;
            foreach (FileInfo file in old)
                file.Delete();
            Console.WriteLine("Deleted.");
        }

        // null for network paths, where free space can't be checked up front
        static DriveInfo GetDrive(string outDir)
        {
            DriveInfo drive;
            try
            {
                drive = new DriveInfo(Path.GetPathRoot(outDir));
            }
            catch (ArgumentException)
            {
                return null;
            }
            if (!drive.IsReady)
                throw new IOException("drive " + drive.Name + " is not ready (is the USB drive plugged in?)");
            return drive;
        }

        // Bytes missing on the destination to write `parts` (0 or less: enough space).
        static long SpaceShortfall(List<Part> parts, string outDir)
        {
            DriveInfo drive = GetDrive(outDir);
            if (drive == null)
                return 0;
            long needed = 0;
            foreach (Part p in parts)
            {
                needed += p.Length;
                var existing = new FileInfo(Path.Combine(outDir, p.FileName));
                if (existing.Exists)
                    needed -= Math.Min(existing.Length, p.Length); // will be overwritten
            }
            return needed - drive.AvailableFreeSpace;
        }

        static void CheckDestination(List<Part> parts, string outDir)
        {
            DriveInfo drive = GetDrive(outDir);
            if (drive == null)
                return;

            long largest = 0;
            foreach (Part p in parts)
                largest = Math.Max(largest, p.Length);
            if (drive.DriveFormat.Equals("FAT32", StringComparison.OrdinalIgnoreCase) && largest > Fat32MaxFileSize)
                throw new IOException(drive.Name + " is FAT32, which cannot hold files over 4 GB. Format the USB drive as exFAT (the PS4 reads exFAT) or use a part size of at most 4294 MB.");

            long missing = SpaceShortfall(parts, outDir);
            if (missing > 0)
                throw new IOException("not enough space on " + drive.Name + ": " + FormatSize(missing) + " more is needed. Delete parts already copied to the PS4, select fewer parts (e.g. just one) or use a smaller part size.");
        }

        static void WritePart(FileStream input, Part part, int totalParts, string path, byte[][] buffers)
        {
            string label = "Part " + part.Number + "/" + totalParts + " " + part.FileName;
            var stopwatch = Stopwatch.StartNew();
            long lastReport = -1000;
            long written = 0;
            bool complete = false;
            var free = new BlockingCollection<byte[]>();
            foreach (byte[] b in buffers)
                free.Add(b);
            var filled = new BlockingCollection<Chunk>();
            var stop = new CancellationTokenSource();
            Task reader = null;
            try
            {
                using (var output = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1))
                {
                    // Reserve the whole part up front (as Explorer does when copying): the file system
                    // allocates once instead of updating its tables on the USB stick for every write.
                    output.SetLength(part.Length);

                    reader = Task.Factory.StartNew(delegate { ReadPart(input, part, free, filled, stop.Token); },
                        stop.Token, TaskCreationOptions.LongRunning, TaskScheduler.Default);

                    foreach (Chunk chunk in filled.GetConsumingEnumerable())
                    {
                        if (cancelRequested)
                            throw new OperationCanceledException();

                        output.Write(chunk.Buffer, 0, chunk.Count);
                        written += chunk.Count;
                        free.Add(chunk.Buffer);

                        if (stopwatch.ElapsedMilliseconds - lastReport >= 500)
                        {
                            lastReport = stopwatch.ElapsedMilliseconds;
                            ReportProgress(label, written, part.Length, stopwatch.Elapsed);
                        }
                    }
                    reader.GetAwaiter().GetResult(); // rethrows a read error
                    output.Flush(true); // make sure it is on the USB stick before the user unplugs it
                }
                complete = true;
            }
            finally
            {
                stop.Cancel();
                if (reader != null)
                {
                    try { reader.Wait(); }
                    catch (AggregateException) { } // already reported, or caused by our own cancel
                }
                stop.Dispose();
                free.Dispose();
                filled.Dispose();
                if (!complete)
                {
                    try { File.Delete(path); }
                    catch (IOException) { }
                }
            }
            ReportProgress(label, written, part.Length, stopwatch.Elapsed);
            Console.WriteLine();
        }

        static void ReadPart(FileStream input, Part part, BlockingCollection<byte[]> free, BlockingCollection<Chunk> filled, CancellationToken token)
        {
            try
            {
                input.Position = part.Offset;
                long remaining = part.Length;
                while (remaining > 0)
                {
                    byte[] buffer = free.Take(token);
                    int want = (int)Math.Min(buffer.Length, remaining);
                    int count = 0;
                    while (count < want)
                    {
                        int read = input.Read(buffer, count, want - count);
                        if (read <= 0)
                            throw new IOException("source file ended early (was it modified while splitting?)");
                        count += read;
                    }
                    filled.Add(new Chunk { Buffer = buffer, Count = count });
                    remaining -= count;
                }
            }
            finally
            {
                filled.CompleteAdding();
            }
        }

        static void ReportProgress(string label, long done, long total, TimeSpan elapsed)
        {
            double seconds = Math.Max(elapsed.TotalSeconds, 0.001);
            double speed = done / seconds;
            string eta = speed > 0 && done < total ? "  ETA " + FormatDuration(TimeSpan.FromSeconds((total - done) / speed)) : "";
            string line = string.Format("\r{0}: {1,5:0.0}%  {2}/{3}  {4:0.0} MB/s{5}",
                label, 100.0 * done / total, FormatSize(done), FormatSize(total), speed / MB, eta);
            Console.Write(line.PadRight(Math.Max(line.Length, Console.IsOutputRedirected ? 0 : Console.WindowWidth - 1)));
        }

        static string Describe(Plan plan, HashSet<int> done)
        {
            var remaining = new List<string>();
            foreach (Part p in plan.Parts)
                if (!done.Contains(p.Number))
                    remaining.Add(p.Number.ToString());
            return string.Join(", ", remaining);
        }

        static string Prompt(string text, string defaultValue)
        {
            while (true)
            {
                Console.Write(text);
                string line = Console.ReadLine();
                if (line == null)
                    throw new OperationCanceledException();
                line = line.Trim();
                if (line.Length > 0)
                    return line;
                if (defaultValue != null)
                    return defaultValue;
            }
        }

        // Drag and drop into a console pastes "C:\path with spaces\x.pkg" (cmd) or & 'C:\...' (PowerShell).
        static string CleanPath(string path)
        {
            path = path.Trim();
            if (path.StartsWith("& "))
                path = path.Substring(2).Trim();
            return path.Trim('"', '\'');
        }

        static string NextValue(string[] args, ref int i)
        {
            if (i + 1 >= args.Length)
                throw new ArgumentException("missing value for " + args[i]);
            return args[++i];
        }

        static long ParsePartSize(string text)
        {
            long mb;
            if (!long.TryParse(text.Trim(), out mb) || mb < 1 || mb > 1000L * 1000L * 1000L)
                throw new ArgumentException("invalid part size '" + text + "' (a whole number of MB, e.g. 14000)");
            return mb;
        }

        static string FormatSize(long bytes)
        {
            if (bytes >= 1000L * MB)
                return (bytes / (1000.0 * MB)).ToString("0.00") + " GB";
            return (bytes / (double)MB).ToString("0.0") + " MB";
        }

        static string FormatDuration(TimeSpan t)
        {
            return t.TotalHours >= 1 ? ((int)t.TotalHours) + t.ToString("\\:mm\\:ss") : t.ToString("mm\\:ss");
        }
    }
}
