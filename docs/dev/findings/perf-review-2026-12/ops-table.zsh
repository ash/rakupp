#!/bin/zsh
# One line a probe from results/ops.tsv and results/mallocs.tsv:
#   ./ops-table.zsh [-m] [OPS.tsv [MALLOCS.tsv]]      -m prints a Markdown table
# ns per iteration on each lane, instructions per iteration on ours and on
# Rakudo, mallocs per iteration in the walk, and our time over Rakudo's. A
# probe whose output differs between rakupp and Rakudo is marked.
here=${0:A:h}; md=0
[[ $1 == -m ]] && { md=1; shift }
ops=${1:-$here/results/ops.tsv}; mal=${2:-$here/results/mallocs.tsv}
awk -F'\t' -v md=$md '
  FNR == 1 { next }
  FILENAME == ARGV[2] { if ($3 == "walk") mc[$1] = $4; next }
  { k = $1; ns[k,$3] = $4; ins[k,$3] = $5; sum[k,$3] = $9
    if (!(k in seen)) { seen[k] = 1; ord[++n] = k } }
  END {
    if (md) { print "| probe | interp ns | walk ns | `--cnp` ns | Rakudo ns | interp instr | walk instr | Rakudo instr | mallocs | × Rakudo |"
              print "|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|" }
    else printf "%-17s %8s %8s %8s %8s | %8s %8s %8s | %6s | %s\n", "probe", "interp", "walk", "cnp", "rakudo", "i.ins", "w.ins", "r.ins", "malloc", "x rakudo"
    for (j = 1; j <= n; j++) { k = ord[j]
      r = ns[k,"rakudo"] > 0 ? ns[k,"interp"] / ns[k,"rakudo"] : 0
      note = (sum[k,"interp"] != sum[k,"rakudo"]) ? " (output differs)" : ""
      if (md) printf "| `%s` | %.1f | %.1f | %.1f | %.1f | %d | %d | %d | %.1f | %.2f%s |\n", k, ns[k,"interp"], ns[k,"walk"], ns[k,"cnp"], ns[k,"rakudo"], ins[k,"interp"], ins[k,"walk"], ins[k,"rakudo"], mc[k], r, note
      else printf "%-17s %8.1f %8.1f %8.1f %8.1f | %8d %8d %8d | %6.1f | %5.2f%s\n", k, ns[k,"interp"], ns[k,"walk"], ns[k,"cnp"], ns[k,"rakudo"], ins[k,"interp"], ins[k,"walk"], ins[k,"rakudo"], mc[k], r, note
    } }' $ops $mal
