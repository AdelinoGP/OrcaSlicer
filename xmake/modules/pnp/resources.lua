--!Build-tree resources/ staging (UpstreamSyncMap ticket 31)
--
-- The GUI resolves resources/ relative to the executable, so the build tree
-- needs <bindir>/resources. Preferred: a link to the source tree (always fresh,
-- free). Fallback: a real directory mirrored on every build.
--
-- WARNING: xmake's os.rmdir/os.tryrm FOLLOW Windows junctions and directory
-- symlinks and delete the files in the target (measured on 3.0.9), including
-- when the link is nested inside the directory being removed. Never remove the
-- link, or a build directory containing it, with those; unlink() below is safe.

local function unlink(dest)
    if is_host("windows") then
        -- rmdir without /s removes the reparse point only
        os.vrunv("cmd", {"/c", "rmdir", dest})
    else
        os.rm(dest)
    end
end

local function link(src, dest)
    -- a junction needs neither Developer Mode nor elevation; a symlink needs
    -- one of them but also works where junctions do not (network targets)
    if is_host("windows") and try {function ()
        os.vrunv("cmd", {"/c", "mklink", "/J", dest, src})
        return true
    end} then
        return true
    end
    return try {function () os.ln(src, dest); return true end}
end

-- make dest an up-to-date copy of src: changed/added files copied, stale removed
local function mirror(src, dest)
    if is_host("windows") then
        -- incremental on size + timestamp. Exit codes below 8 are success.
        local code = os.execv("robocopy", {src, dest, "/MIR", "/R:1", "/W:1",
            "/NFL", "/NDL", "/NJH", "/NJS", "/NP"}, {try = true})
        assert(code and code >= 0 and code < 8,
            "resources: robocopy %s -> %s failed (exit %s)", src, dest, code)
    else
        os.rm(dest)
        os.cp(src, dest)
    end
end

function stage(src, dest)
    src, dest = path.translate(src), path.translate(dest)
    -- os.readlink cannot read Windows links, so the target a link was made for
    -- is recorded beside it; a moved checkout then relinks.
    local stamp = dest .. ".link"
    if os.islink(dest) then
        if os.isfile(stamp) and io.readfile(stamp) == src and os.isdir(dest) then
            return
        end
        -- must succeed before anything below writes into dest
        unlink(dest)
    end
    os.tryrm(stamp)
    if not os.exists(dest) and link(src, dest) then
        io.writefile(stamp, src)
        return
    end
    mirror(src, dest)
end
