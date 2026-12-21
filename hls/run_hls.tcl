# Usage (from hls/):
#   vitis_hls -f run_hls.tcl -tclargs <module> [csim] [csynth] [cosim]
# Fallback when vitis_hls is not installed (vitis-run takes no extra args after
# --tcl, so module and steps come from the environment):
#   HLS_MODULE=<module> HLS_STEPS="csim csynth" vitis-run --mode hls --tcl run_hls.tcl
# DATA_W / DATA_I are read from the environment if set.

set script_dir [file dirname [file normalize [info script]]]
set repo_dir   [file dirname $script_dir]
set vec_dir    [file normalize $repo_dir/tests/vectors]

set args {}
if {[info exists ::env(HLS_MODULE)]} {
    # vitis-run fallback: its own ::argv is not ours
    set steps_env ""
    if {[info exists ::env(HLS_STEPS)]} { set steps_env $::env(HLS_STEPS) }
    set args [concat $::env(HLS_MODULE) $steps_env]
} elseif {[info exists ::argv]} {
    set args $::argv
}
if {[llength $args] == 0} { puts "ERROR: no module given"; exit 1 }
set module [lindex $args 0]
set steps  [lrange $args 1 end]
if {[llength $steps] == 0} { set steps {csim csynth} }

# module -> source directory, top function, extra sources
array set dirs  {m1_cfo m1_cfo m2_fft m2_fft m3_eq m3_eq m4_demap m4_demap top top}
array set tops  {m1_cfo m1_cfo m2_fft m2_fft m3_eq m3_eq m4_demap m4_demap top ofdm_rx}
if {![info exists dirs($module)]} { puts "ERROR: unknown module $module"; exit 1 }
set dir  $dirs($module)
set top  $tops($module)
set tbname [expr {$module eq "top" ? "tb_ofdm_rx.cpp" : "tb_$module.cpp"}]

set cflags "-I$script_dir"
foreach v {DATA_W DATA_I} {
    if {[info exists ::env($v)]} { append cflags " -D$v=$::env($v)" }
}

cd $script_dir
open_project -reset proj_$module
set_top $top
if {$module eq "top"} {
    foreach m {m1_cfo m2_fft m3_eq m4_demap} {
        add_files $script_dir/$m/$m.cpp -cflags $cflags
    }
    add_files $script_dir/top/ofdm_rx.cpp -cflags $cflags
} else {
    add_files $script_dir/$dir/$module.cpp -cflags $cflags
}
add_files -tb $script_dir/$dir/$tbname -cflags $cflags
open_solution -reset sol1 -flow_target vivado
set_part xc7z020clg400-1
create_clock -period 10 -name default

if {[lsearch $steps csim] >= 0}    { csim_design -argv $vec_dir }
if {[lsearch $steps csynth] >= 0}  { csynth_design }
if {[lsearch $steps cosim] >= 0}   { cosim_design -argv $vec_dir }
exit
