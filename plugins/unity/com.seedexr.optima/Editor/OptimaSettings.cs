// optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
// Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE.md).
//
// Project Settings > optima. The levels are shared by the project (ProjectSettings/OptimaSettings.asset); the path of
// the executable differs between machines, so it stays with the user (UserSettings/OptimaSettings.asset).
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Seedexr.Optima {

[FilePath("ProjectSettings/OptimaSettings.asset", FilePathAttribute.Location.ProjectFolder)]
public sealed class OptimaSettings : ScriptableSingleton<OptimaSettings> {
    [Tooltip("Share of the triangles kept by LOD1, LOD2 and so on, decreasing. LOD0 is the original.")]
    public float[] lodRatios = { 0.5f, 0.25f, 0.1f };
    [Tooltip("Screen height, as a fraction, below which LOD0, LOD1 and so on give way to the next. The last one culls.")]
    public float[] screenHeights = { 0.5f, 0.25f, 0.1f, 0.02f };
    [Range(0.01f, 1f), Tooltip("Share of the triangles kept by Reduce.")]
    public float reduceRatio = 0.5f;

    void OnEnable() => hideFlags &= ~HideFlags.NotEditable;  // a ScriptableSingleton is not editable by default

    public void Save() => Save(true);

    /// What is wrong with the settings that Create LODs (lods) or Reduce uses, or null.
    public string Problem(bool lods) {
        if (!lods) return reduceRatio > 0 && reduceRatio <= 1 ? null : "The reduction ratio must be more than 0 and at most 1.";
        if (lodRatios.Length == 0) return "Add at least one LOD ratio.";
        for (var i = 0; i < lodRatios.Length; i++) {
            if (lodRatios[i] <= 0 || lodRatios[i] > 1) return "LOD ratios must be more than 0 and at most 1.";
            if (i > 0 && lodRatios[i] >= lodRatios[i - 1]) return "LOD ratios must decrease.";
        }
        if (screenHeights.Length != lodRatios.Length + 1)
            return $"Give {lodRatios.Length + 1} screen heights: one for LOD0 and one for each ratio.";
        for (var i = 0; i < screenHeights.Length; i++) {
            if (screenHeights[i] <= 0 || screenHeights[i] >= 1) return "Screen heights must be between 0 and 1.";
            if (i > 0 && screenHeights[i] >= screenHeights[i - 1]) return "Screen heights must decrease.";
        }
        return null;
    }

    [SettingsProvider]
    static SettingsProvider Provider() => new SettingsProvider("Project/optima", SettingsScope.Project) {
        keywords = new[] { "optima", "LOD", "reduce", "executable" },
        guiHandler = _ => {
            var user = new SerializedObject(OptimaUserSettings.instance);
            var project = new SerializedObject(instance);
            EditorGUI.BeginChangeCheck();
            using (new EditorGUILayout.HorizontalScope()) {
                var executable = user.FindProperty(nameof(OptimaUserSettings.executable));
                EditorGUILayout.PropertyField(executable, new GUIContent("Executable (this user)"));
                if (GUILayout.Button("Browse", GUILayout.Width(70))) {
                    var path = EditorUtility.OpenFilePanel("Choose the optima executable", "", "");
                    if (path != "") {
                        executable.stringValue = path;
                        GUI.changed = true;
                    }
                }
            }
            try {
                EditorGUILayout.HelpBox("Uses " + OptimaTools.FindExecutable(), MessageType.Info);
            } catch (OptimaException e) {
                EditorGUILayout.HelpBox(e.Message, MessageType.Error);
            }
            EditorGUILayout.PropertyField(project.FindProperty(nameof(lodRatios)));
            EditorGUILayout.PropertyField(project.FindProperty(nameof(screenHeights)));
            EditorGUILayout.PropertyField(project.FindProperty(nameof(reduceRatio)));
            if (EditorGUI.EndChangeCheck()) {
                user.ApplyModifiedProperties();
                project.ApplyModifiedProperties();
                OptimaUserSettings.instance.Save();
                instance.Save();
            }
            foreach (var problem in new[] { instance.Problem(true), instance.Problem(false) }.Where(p => p != null))
                EditorGUILayout.HelpBox(problem, MessageType.Error);
        }
    };
}

[FilePath("UserSettings/OptimaSettings.asset", FilePathAttribute.Location.ProjectFolder)]
public sealed class OptimaUserSettings : ScriptableSingleton<OptimaUserSettings> {
    [Tooltip("Path of the optima executable. Empty: PATH and the usual install folders. OPTIMA wins.")]
    public string executable = "";

    void OnEnable() => hideFlags &= ~HideFlags.NotEditable;

    public void Save() => Save(true);
}

}
