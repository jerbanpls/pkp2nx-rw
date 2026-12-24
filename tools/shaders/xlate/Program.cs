// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// o2n_xlate: the offline shader translator. It hands Ampere (NVN2) machine code to the Ryujinx shader library
// (third_party/ryujinx-shader) and writes GLSL, which uam then compiles for Maxwell, or SPIR-V.
// tools/shaders/o2n_shbuild.py writes the job list and runs it.
//
//   o2n_xlate selftest
//   o2n_xlate <glsl|spirv> <jobs.json> <out file> [host.json]
//
// jobs.json is an array of jobs (see Job.cs). host.json is an object {"QueryHost...": bool} that replaces
// answers about what the compiler of the output supports (see Accessor.Host.cs).
//
// The out file gets, for each shader, a line "<key> <size> <size>", the GLSL or SPIR-V of the first size and
// its description, JSON, of the second. A shader that fails is one stderr line,
// "FAIL<tab>key<tab>stage<tab>exception: message<tab>place"; the last stdout line is "translated: N ok, M failed".
// Exit status 0 when every job succeeded, 1 when any failed. O2N_DEBUGMODE=1 translates in the library's debug
// mode, O2N_STACK=1 prints a failure's whole stack.

using System;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;

static class Program
{
    static int Main(string[] args)
    {
        return args is ["selftest"] ? SelfTest() : TranslateAll(args);
    }

    // Every test runs, so all of their lines are printed.
    static int SelfTest() => HalfLaneTest.Run() | PredLutTest.Run() | TextureQuerySizeTest.Run();

    static int TranslateAll(string[] args)
    {
        bool glsl = args[0] == "glsl";
        JsonArray jobs = JsonNode.Parse(File.ReadAllText(args[1])).AsArray();
        JsonObject host = args.Length > 3 ? JsonNode.Parse(File.ReadAllText(args[3])).AsObject() : null;
        using var run = new Translation(glsl, host, args[2]);

        int failed = 0;

        foreach (JsonObject job in jobs)
        {
            string key = (string)job["key"];
            string stage = (string)job["stage"];

            try
            {
                run.Translate(job, key, stage);
            }
            catch (Exception e)
            {
                failed++;
                Report(e, key, stage);
            }
        }

        Console.WriteLine($"translated: {jobs.Count - failed} ok, {failed} failed");

        return failed == 0 ? 0 : 1;
    }

    static void Report(Exception e, string key, string stage)
    {
        if (Environment.GetEnvironmentVariable("O2N_STACK") == "1")
        {
            Console.Error.WriteLine(e.ToString());
        }

        // The library's innermost frame says where it gave up.
        string place = (e.StackTrace ?? "").Split('\n').FirstOrDefault(line => line.Contains("Ryujinx"))?.Trim() ?? "";
        string message = e.Message.Split('\n')[0];

        Console.Error.WriteLine($"FAIL\t{key}\t{stage}\t{e.GetType().Name}: {message}\t{place}");
    }
}
