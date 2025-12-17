import os
import subprocess
import shutil
import re
import sys

# Configuration
APPS = ["vecadd", "sgemm", "saxpy", "demo", "basic", "kernel_locality", "kernel_latency"]
SCHEDULERS = ["GTO", "TL"]
RESULTS_DIR = "results"
BUILD_LOG = "run.log"
BLACKBOX_SCRIPT = "./ci/blackbox.sh"

def setup_results_dir():
    if os.path.exists(RESULTS_DIR):
        shutil.rmtree(RESULTS_DIR)
    os.makedirs(RESULTS_DIR)

def run_experiment(app, scheduler):
    print(f"Running {app} with {scheduler} scheduler...")
    
    # Set environment variable
    env = os.environ.copy()
    env["VORTEX_SCHED"] = scheduler
    
    # Construct command
    cmd = [BLACKBOX_SCRIPT,  f"--app={app}"]
    
    try:
        # Run the simulation
        result = subprocess.run(
            cmd, 
            env=env, 
            check=True, 
            stdout=subprocess.PIPE, 
            stderr=subprocess.PIPE,
            universal_newlines=True
        )
        
        # Copy log file
        if os.path.exists(BUILD_LOG):
            dest_log = os.path.join(RESULTS_DIR, f"{app}_{scheduler}.log")
            shutil.copy(BUILD_LOG, dest_log)
            print(f"  Log saved to {dest_log}")
            return True
        else:
            print(f"  Error: Log file {BUILD_LOG} not found!")
            return False
            
    except subprocess.CalledProcessError as e:
        print(f"  Error running simulation: {e}")
        print(f"  Stderr: {e.stderr}")
        return False

def parse_log(log_file):
    cycles = 0
    ipc = 0.0
    
    try:
        with open(log_file, 'r') as f:
            content = f.read()
            
            # Extract Total Cycles
            # Pattern might vary, looking for something like "Total Cycles: 12345"
            cycles_match = re.search(r"Total Cycles:\s+(\d+)", content)
            if cycles_match:
                cycles = int(cycles_match.group(1))
            
            # Extract IPC
            # Pattern might vary, looking for something like "IPC: 0.1234"
            ipc_match = re.search(r"IPC:\s+([\d\.]+)", content)
            if ipc_match:
                ipc = float(ipc_match.group(1))
                
    except Exception as e:
        print(f"Error parsing {log_file}: {e}")
        
    return cycles, ipc

def generate_report():
    print("\n" + "="*60)
    print(f"{'App':<20} | {'GTO Cycles':<12} | {'TL Cycles':<12} | {'Diff (%)':<10}")
    print("-" * 60)
    
    for app in APPS:
        gto_log = os.path.join(RESULTS_DIR, f"{app}_GTO.log")
        tl_log = os.path.join(RESULTS_DIR, f"{app}_TL.log")
        
        gto_cycles = 0
        tl_cycles = 0
        
        if os.path.exists(gto_log):
            gto_cycles, _ = parse_log(gto_log)
            
        if os.path.exists(tl_log):
            tl_cycles, _ = parse_log(tl_log)
            
        diff_str = "N/A"
        if gto_cycles > 0 and tl_cycles > 0:
            diff = ((tl_cycles - gto_cycles) / gto_cycles) * 100
            diff_str = f"{diff:+.1f}%"
            
        print(f"{app:<20} | {gto_cycles:<12} | {tl_cycles:<12} | {diff_str:<10}")
    
    print("="*60 + "\n")

def main():
    setup_results_dir()
    
    for app in APPS:
        for scheduler in SCHEDULERS:
            run_experiment(app, scheduler)
            
    generate_report()

if __name__ == "__main__":
    main()
