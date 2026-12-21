"""Generates the source that defines BuildCommit() (include/shared/BuildStamp.h)."""

def _build_stamp_source_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".cpp")

    # ctx.info_file is stable-status.txt, with the STABLE_ lines of workspace_status.bat. As an
    # ordinary input it reruns this action only when one of them changes. --stamp and
    # --nostamp make no difference here: `bazel test` defaults to --nostamp, and build.bat ships
    # the binaries it builds.
    ctx.actions.run(
        executable = ctx.executable._writer,
        arguments = [ctx.info_file.path, out.path],
        inputs = [ctx.info_file],
        outputs = [out],
        mnemonic = "BuildStamp",
    )
    return [DefaultInfo(files = depset([out]))]

build_stamp_source = rule(
    implementation = _build_stamp_source_impl,
    attrs = {
        "_writer": attr.label(
            default = "//bazel:write_build_stamp.bat",
            allow_single_file = True,
            executable = True,
            cfg = "exec",
        ),
    },
)
