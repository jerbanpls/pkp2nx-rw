// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

using Ryujinx.Graphics.Shader.Translation;
using System.Collections.Generic;
using System.Linq;

namespace Ryujinx.Graphics.Shader.CodeGen.Glsl
{
    // PKP2NX: the inputs of a pixel shader that picks one by a computed number (IPA.IDX).
    //
    // GLSL can only index an array, and all elements of an input array are interpolated alike, while the shader's header has a mode
    // for each location. With the wrong one a material's number, say, is blended between vertices into another
    // material's. So where the modes differ, each location is an input of its own and main starts by collecting
    // them in an ordinary array. The rule, also which mode counts for a location, is nxnative's (a7df99f8, for SPIR-V).
    static class IndexedFragmentInputs
    {
        private const string Array = DefaultNames.IAttributePrefix;

        public static void Declare(CodeGenContext context)
        {
            List<(int Location, PixelImap Mode)> inputs = [];

            for (int location = 0; location < Constants.MaxAttributes; location++)
            {
                ImapPixelType components = context.Definitions.ImapTypes[location];
                PixelImap mode = components.GetFirstUsedType();

                if (mode == PixelImap.Unused)
                {
                    continue;
                }

                PixelImap[] all = [components.X, components.Y, components.Z, components.W];

                if (all.Any(other => other != mode && other != PixelImap.Unused))
                {
                    context.Logger.Log($"Indexed fragment input location {location} has mixed component interpolation modes ({string.Join(", ", all)}); using {mode}.");
                }

                inputs.Add((location, mode));
            }

            PixelImap[] modes = [.. inputs.Select(input => input.Mode).Distinct()];

            if (modes.Length <= 1)
            {
                context.AppendLine($"layout (location = 0) {Qualifier(modes.FirstOrDefault(PixelImap.Unused))}in vec4 {Array}[{Constants.MaxAttributes}];");
            }
            else
            {
                foreach ((int location, PixelImap mode) in inputs)
                {
                    context.AppendLine($"layout (location = {location}) {Qualifier(mode)}in vec4 {Single(location)};");
                }

                context.AppendLine($"vec4 {Array}[{Constants.MaxAttributes}];");
                context.IndexedFragmentInputs = [.. inputs.Select(input => input.Location)];
            }

            context.AppendLine();
        }

        // The first lines of main.
        public static void Collect(CodeGenContext context)
        {
            if (context.IndexedFragmentInputs is not int[] locations)
            {
                return;
            }

            foreach (int location in locations)
            {
                context.AppendLine($"{Array}[{location}] = {Single(location)};");
            }

            context.AppendLine();
        }

        private static string Single(int location) => $"{Array}_s{location}";

        private static string Qualifier(PixelImap mode)
        {
            if (mode == PixelImap.Constant)
            {
                return "flat ";
            }

            return mode == PixelImap.ScreenLinear ? "noperspective " : "";
        }
    }
}
