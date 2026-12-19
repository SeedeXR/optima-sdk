// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// The part of Project Settings > optima that differs between machines: UserSettings/OptimaSettings.asset.
// In its own file, as Unity can only load a ScriptableObject whose class has a file of the same name.
using UnityEditor;
using UnityEngine;

namespace Seedexr.Optima {

[FilePath("UserSettings/OptimaSettings.asset", FilePathAttribute.Location.ProjectFolder)]
public sealed class OptimaUserSettings : ScriptableSingleton<OptimaUserSettings> {
    [Tooltip("Path of the optima executable. Empty: PATH and the usual install folders. OPTIMA wins.")]
    public string executable = "";

    void OnEnable() => hideFlags &= ~HideFlags.NotEditable;

    public void Save() => Save(true);
}

}
