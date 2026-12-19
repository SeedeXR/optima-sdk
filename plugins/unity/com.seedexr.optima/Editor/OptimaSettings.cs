// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// Project Settings > optima, saved in ProjectSettings/OptimaSettings.asset.
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Seedexr.Optima {

[FilePath("ProjectSettings/OptimaSettings.asset", FilePathAttribute.Location.ProjectFolder)]
public sealed class OptimaSettings : ScriptableSingleton<OptimaSettings> {
    [Tooltip("Path of the optima executable. Empty: the OPTIMA environment variable, PATH and the usual install folders.")]
    public string executable = "";
    [Tooltip("Share of the triangles kept by LOD1, LOD2 and so on. LOD0 is the original.")]
    public float[] lodRatios = { 0.5f, 0.25f, 0.1f };
    [Tooltip("Screen height, as a fraction, below which LOD0, LOD1 and so on give way to the next. The last one culls.")]
    public float[] screenHeights = { 0.5f, 0.25f, 0.1f, 0.02f };
    [Range(0.01f, 1f), Tooltip("Share of the triangles kept by Reduce.")]
    public float reduceRatio = 0.5f;

    void OnEnable() => hideFlags &= ~HideFlags.NotEditable;  // a ScriptableSingleton is not editable by default

    public void Save() => Save(true);

    /// What is wrong with the settings, or null.
    public string Problem() {
        if (lodRatios.Length == 0) return "Add at least one LOD ratio.";
        if (lodRatios.Any(r => r <= 0 || r >= 1)) return "LOD ratios must be between 0 and 1.";
        if (screenHeights.Length != lodRatios.Length + 1)
            return $"Give {lodRatios.Length + 1} screen heights: one for LOD0 and one for each ratio.";
        for (var i = 0; i < screenHeights.Length; i++) {
            if (screenHeights[i] <= 0 || screenHeights[i] >= 1) return "Screen heights must be between 0 and 1.";
            if (i > 0 && screenHeights[i] >= screenHeights[i - 1]) return "Screen heights must decrease.";
        }
        return reduceRatio > 0 && reduceRatio <= 1 ? null : "The reduction ratio must be between 0 and 1.";
    }

    [SettingsProvider]
    static SettingsProvider Provider() => new SettingsProvider("Project/optima", SettingsScope.Project) {
        keywords = new[] { "optima", "LOD", "reduce", "executable" },
        guiHandler = _ => {
            var settings = instance;
            var serialized = new SerializedObject(settings);
            EditorGUI.BeginChangeCheck();
            using (new EditorGUILayout.HorizontalScope()) {
                EditorGUILayout.PropertyField(serialized.FindProperty(nameof(executable)));
                if (GUILayout.Button("Browse", GUILayout.Width(70))) {
                    var path = EditorUtility.OpenFilePanel("Choose the optima executable", "", "");
                    if (path != "") {
                        serialized.FindProperty(nameof(executable)).stringValue = path;
                        GUI.changed = true;
                    }
                }
            }
            try {
                EditorGUILayout.HelpBox("Uses " + OptimaTools.FindExecutable(), MessageType.Info);
            } catch (OptimaException e) {
                EditorGUILayout.HelpBox(e.Message, MessageType.Error);
            }
            EditorGUILayout.PropertyField(serialized.FindProperty(nameof(lodRatios)));
            EditorGUILayout.PropertyField(serialized.FindProperty(nameof(screenHeights)));
            EditorGUILayout.PropertyField(serialized.FindProperty(nameof(reduceRatio)));
            if (EditorGUI.EndChangeCheck()) {
                serialized.ApplyModifiedProperties();
                settings.Save();
            }
            var problem = settings.Problem();
            if (problem != null) EditorGUILayout.HelpBox(problem, MessageType.Error);
        }
    };
}

}
