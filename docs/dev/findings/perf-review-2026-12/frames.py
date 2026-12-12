# lldb command `frames`: the bytes of stack each C++ frame of the stopped
# thread holds, innermost first. Used by frames.zsh.
#
# A frame's size is the caller's stack pointer minus its own. Inlined frames
# share a stack pointer with the function they were inlined into; they are
# printed with a dot. A negative size next to an equal positive one is a tail
# call lldb could not place; read the two lines as one frame.
import lldb


def frames(debugger, command, result, internal_dict):
    thread = debugger.GetSelectedTarget().GetProcess().GetSelectedThread()
    fs = list(thread.frames)
    for i, f in enumerate(fs):
        name = (f.GetFunctionName() or '?').split('(')[0]
        if f.IsInlined() or i + 1 == len(fs):
            print("%7s  %s" % ('.', name))
        else:
            j = i + 1
            while j + 1 < len(fs) and fs[j].IsInlined():
                j += 1
            print("%7d  %s" % (fs[j].GetSP() - f.GetSP(), name))


def __lldb_init_module(debugger, internal_dict):
    debugger.HandleCommand('command script add -f frames.frames frames')
