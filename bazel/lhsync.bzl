"""Generates the sources that LHSync's CMake build generates. See lhsync_codegen.cpp."""

def _lhsync_generated_impl(ctx):
    ctx.actions.run(
        executable = ctx.executable._codegen,
        arguments = [ctx.attr.kind, ctx.outputs.out.path] + [f.path for f in ctx.files.srcs],
        inputs = ctx.files.srcs,
        outputs = [ctx.outputs.out],
        mnemonic = "LHSyncCodegen",
    )
    return [DefaultInfo(files = depset([ctx.outputs.out]))]

lhsync_generated = rule(
    implementation = _lhsync_generated_impl,
    attrs = {
        "kind": attr.string(mandatory = True, values = ["version", "manifests", "rigs", "payloads"]),
        "srcs": attr.label_list(mandatory = True, allow_files = True),
        "out": attr.output(mandatory = True),
        "_codegen": attr.label(
            default = "//bazel:lhsync_codegen",
            executable = True,
            cfg = "exec",
        ),
    },
)
