#!/usr/bin/env python3
import tkinter as tk
from tkinter import ttk, filedialog, messagebox, Toplevel, Menu
import re
from pathlib import Path
import traceback

class IBParser:
    def __init__(self, filepath):
        self.filepath = Path(filepath)
        self.ibs = []  # List of IBs, each IB is a dict with 'items' and 'name'
        self._parse()

    def _extract_ib_name(self, line):
        """
        Extract clean IB name from separator line, removing all extra dashes and formatting.
        Examples:
          "------------------ GFX begin (dw = 0) ------------------" -> "GFX IB"
          "----------------- Preamble IB (GFX -----------------)" -> "Preamble IB (GFX)"
          "Main IB begin - GFX -" -> "Main IB (GFX)"
        """
        # Remove all leading/trailing dashes and whitespace
        clean_line = line.strip().strip('-').strip()

        # Replace sequences of dashes/spaces with single space
        clean_line = re.sub(r'[-\s]+', ' ', clean_line).strip()

        # Case 1: Pattern like "X IB begin Y" or "X IB start Y"
        ib_begin_match = re.search(r'^(.*?)\s+IB\s+(?:begin|start)\s+(.*?)$', clean_line, re.IGNORECASE)
        if ib_begin_match:
            prefix = ib_begin_match.group(1).strip()
            suffix = ib_begin_match.group(2).strip()

            # Clean suffix: keep only alphanumeric and spaces
            suffix = re.sub(r'[^a-zA-Z0-9\s]', '', suffix).strip()

            if prefix.lower() == 'gfx' and not suffix:
                return "GFX IB"
            elif prefix and suffix:
                return f"{prefix} IB ({suffix})"
            elif prefix:
                return f"{prefix} IB"
            elif suffix:
                return f"IB ({suffix})"
            else:
                return "Main IB"

        # Case 2: Pattern like "GFX begin" or "Compute begin"
        begin_match = re.search(r'^(.*?)\s+begin(?:\s+|$)', clean_line, re.IGNORECASE)
        if begin_match:
            prefix = begin_match.group(1).strip()
            if re.search(r'gfx', prefix, re.IGNORECASE):
                return "GFX IB"
            elif re.search(r'compute', prefix, re.IGNORECASE):
                return "Compute IB"
            elif prefix:
                return f"{prefix} IB"
            else:
                return "Main IB"

        # Case 3: Pattern like "Preamble IB (GFX" - incomplete but has IB name
        ib_match = re.search(r'^(.*?)\s+IB\s*(?:\((.*?)\s*)?$', clean_line, re.IGNORECASE)
        if ib_match:
            prefix = ib_match.group(1).strip()
            suffix = ib_match.group(2).strip() if ib_match.group(2) else ""

            # Clean suffix
            suffix = re.sub(r'[^a-zA-Z0-9\s]', '', suffix).strip()

            if prefix.lower() == 'gfx' and not suffix:
                return "GFX IB"
            elif prefix and suffix:
                return f"{prefix} IB ({suffix})"
            elif prefix:
                return f"{prefix} IB"
            else:
                return "Main IB"

        # Default fallback
        return "Main IB"

    def _split_into_ibs(self, lines):
        """
        Split lines into IB segments using proper separator detection.
        Only lines starting with '-' followed by "begin/start" are treated as separators.
        """
        segments = []
        current_segment = []
        current_ib_name = "GFX IB"  # Default name for single IB files

        # Pattern to match IB separator lines like "- GFX begin (dw = 0) -"
        # Must start with '-' and contain "begin" or "start" as a word boundary
        separator_pattern = re.compile(r'^-\s*(.*?)\s*(?:IB\s+)?(begin|start)\b', re.IGNORECASE)

        for line in lines:
            line_stripped = line.strip()

            # Skip empty lines
            if not line_stripped:
                continue

            # Check if this is an IB separator line (must start with '-' followed by text)
            if line_stripped.startswith('-') and len(line_stripped) > 1:
                # Try to extract IB name from separator
                match = separator_pattern.match(line_stripped)
                if match:
                    ib_name = self._extract_ib_name(line_stripped)

                    # Save current segment if not empty (but not for the very first separator)
                    if current_segment:
                        segments.append({
                            'name': current_ib_name,
                            'lines': current_segment.copy()
                        })
                        current_segment = []

                    current_ib_name = ib_name
                    continue  # Skip separator line

                # Skip other comment lines starting with '-' that aren't separators
                continue

            # Add command lines and register data to current segment
            current_segment.append(line)

        # Add last segment if not empty
        if current_segment:
            segments.append({
                'name': current_ib_name,
                'lines': current_segment.copy()
            })

        # Edge case: if we somehow got no segments, create one from all lines
        if not segments:
            # Filter out comment lines starting with '-'
            filtered_lines = [l for l in lines if l.strip() and not l.strip().startswith('-')]
            segments.append({
                'name': "GFX IB",
                'lines': filtered_lines
            })

        return segments

    def _remove_ansi_codes(self, text):
        """Remove ANSI color codes and other formatting symbols from text"""
        # Remove ANSI escape sequences (e.g., \033[31m, \033[0m)
        ansi_pattern = re.compile(r'\x1b\[[0-9;]*m')
        text = ansi_pattern.sub('', text)
        
        # Remove other control characters
        text = re.sub(r'[\x00-\x08\x0b-\x0c\x0e-\x1f\x7f]', '', text)
        
        return text

    def _is_draw_command(self, cmd_type):
        """Check if command is a draw command"""
        # DRAW_* variants
        if cmd_type.startswith('DRAW_'):
            return True
        # DISPATCH_TASKMESH_GFX is classified as draw (graphics)
        if 'DISPATCH_TASKMESH_GFX' in cmd_type:
            return True
        # DISPATCH_MESH variants are draw commands
        if cmd_type.startswith('DISPATCH_MESH'):
            return True
        return False

    def _is_dispatch_command(self, cmd_type):
        """Check if command is a dispatch/compute command"""
        # Generic DISPATCH
        if cmd_type.startswith('DISPATCH_DIRECT') or cmd_type.startswith('DISPATCH_INDIRECT'):
            return True
        # Task shader dispatch is compute, not graphics
        if cmd_type.startswith('DISPATCH_TASKMESH') and cmd_type.endswith('ACE'):
            return True
        return False

    def _is_set_reg_command(self, cmd_type):
        """Check if command is a register setup command"""
        # Generic pattern: SET_*_REG*
        return re.match(r'^SET_(?:CONTEXT|SH|UCONFIG)_REG', cmd_type) is not None

    def _parse(self):
        with open(self.filepath, 'rb') as f:
            raw_data = f.read()

        try:
            text = raw_data.decode('utf-8-sig')
        except UnicodeDecodeError:
            try:
                text = raw_data.decode('utf-8')
            except UnicodeDecodeError:
                text = raw_data.decode('latin-1', errors='replace')

        # Remove ANSI codes and formatting symbols
        text = self._remove_ansi_codes(text)

        # Split file into lines
        lines = [l.rstrip('\r\n') for l in text.splitlines()]
        ib_segments = self._split_into_ibs(lines)

        # Parse each IB segment
        for segment_info in ib_segments:
            ib_name = segment_info['name']
            items = self._parse_ib_segment(segment_info['lines'])
            self.ibs.append({
                'name': ib_name,
                'items': items
            })

    def _parse_ib_segment(self, lines):
        """Parse a single IB segment (list of lines) into items"""
        items = []
        pending_graphics_regs = []
        pending_compute_regs = []
        draw_counter = 0

        i = 0
        while i < len(lines):
            line = lines[i].rstrip()

            # Precise command header detection: 'c' + 7 hex digits + space + command type
            cmd_match = re.match(r'^c[0-9a-fA-F]{7}\s+([A-Z_][A-Z0-9_]*)', line)
            if cmd_match:
                raw_cmd_type = cmd_match.group(1)

                # Skip register value lines (e.g., "c00000000 PA_SU_PRIM_FILTER_CNTL")
                # These are GPU register addresses, not GPU commands
                if re.match(r'^(PA|CB|DB|SPI|VGT|GE|COMPUTE|SX|TA|GRBM|CP)_[A-Z0-9_]+$', raw_cmd_type):
                    i += 1
                    continue

                cmd_type = re.sub(r'\s*\(.*?\)', '', raw_cmd_type).strip()
                cmd_lines = [line]
                i += 1

                # Collect all subsequent lines belonging to this command
                while i < len(lines):
                    next_line = lines[i].rstrip()
                    next_cmd_match = re.match(r'^c[0-9a-fA-F]{7}\s+([A-Z_]+)', next_line)
                    if next_cmd_match:
                        next_raw_type = next_cmd_match.group(1)
                        # Stop if next line is a command (starts with GPU cmd address)
                        if not re.match(r'^(PA|CB|DB|SPI|VGT|GE|COMPUTE|SX|TA)_[A-Z0-9_]+$', next_raw_type):
                            break
                    cmd_lines.append(next_line)
                    i += 1

                # Classify command type
                is_draw = self._is_draw_command(cmd_type)
                is_dispatch = self._is_dispatch_command(cmd_type)
                is_set_reg = self._is_set_reg_command(cmd_type)

                if is_draw or is_dispatch:
                    # Create Draw node
                    if is_dispatch:
                        state_regs = pending_compute_regs.copy()
                        pending_compute_regs.clear()
                    else:
                        state_regs = pending_graphics_regs.copy()
                        pending_graphics_regs.clear()

                    items.append({
                        'type': 'draw',
                        'draw_index': draw_counter,
                        'is_compute': is_dispatch,
                        'state_regs': state_regs,
                        'draw_cmd': {
                            'cmd_type': cmd_type,
                            'lines': cmd_lines,
                            'fields': self._parse_command_fields(cmd_lines)
                        }
                    })
                    draw_counter += 1

                elif is_set_reg:
                    # Accumulate registers
                    parsed_regs = self._parse_registers(cmd_type, cmd_lines)
                    for reg in parsed_regs:
                        if reg['reg_name'].startswith('COMPUTE_'):
                            pending_compute_regs.append(reg)
                        else:
                            pending_graphics_regs.append(reg)

                else:
                    # Other commands as top-level nodes, parse their fields
                    cmd_fields = self._parse_command_fields(cmd_lines)
                    items.append({
                        'type': 'top_cmd',
                        'cmd_type': cmd_type,
                        'lines': cmd_lines,
                        'fields': cmd_fields
                    })
            else:
                i += 1

        # Handle trailing registers - discard them as they're not associated with any draw/dispatch
        # Trailing registers typically represent incomplete state and shouldn't be displayed

        return items

    def _parse_registers(self, cmd_type, cmd_lines):
        """Parse registers from SET_*_REG commands"""
        if len(cmd_lines) < 3:  # Need at least: command line + addr line + at least one register
            return []

        base_addr = 0
        addr_match = re.match(r'^\s*([0-9a-fA-F]{1,8})', cmd_lines[1].strip())
        if addr_match:
            try:
                base_addr = int(addr_match.group(1), 16)
            except ValueError:
                base_addr = 0

        reg_cmds = []
        reg_index = 0
        for i in range(2, len(cmd_lines)):
            line = cmd_lines[i].strip()
            if not line:
                continue

            # Match register line
            reg_match = re.match(r'^\s*([0-9a-fA-F]{8})\s{2,}([A-Z][A-Z0-9_]*)', line)
            if not reg_match:
                continue

            value_hex = reg_match.group(1).lower()
            reg_name = reg_match.group(2)

            # Determine register type
            cmd_type_upper = cmd_type.upper()
            if 'CONTEXT' in cmd_type_upper:
                tag = 'context'
                reg_type = 'CONTEXT'
            elif 'SH_REG' in cmd_type_upper:
                tag = 'shader'
                reg_type = 'SHADER'
            elif 'UCONFIG' in cmd_type_upper:
                tag = 'uconfig'
                reg_type = 'UCONFIG'
            else:
                tag = 'other'
                reg_type = 'OTHER'

            # Extract fields
            fields = []
            j = i + 1
            while j < len(cmd_lines):
                f_line = cmd_lines[j].strip()
                if not f_line or f_line.startswith('(') or 'RESERVED' in f_line.upper():
                    break
                # Field line characteristics
                if re.match(r'^[A-Z][A-Z0-9_]+\s*=', f_line):
                    field_match = re.match(r'^([A-Z0-9_]+)\s*=\s*(.+)$', f_line)
                    if field_match:
                        fields.append({
                            'name': field_match.group(1),
                            'value': field_match.group(2).strip()
                        })
                        j += 1
                        continue
                break

            current_addr = base_addr + reg_index
            reg_cmds.append({
                'is_register': True,
                'cmd_type': cmd_type,
                'reg_type': reg_type,
                'tag': tag,
                'addr_offset': f"{current_addr:08x}",
                'reg_name': reg_name,
                'value': value_hex,
                'fields': fields
            })
            reg_index += 1

        return reg_cmds

    def _parse_command_fields(self, cmd_lines):
        """Parse fields from non-register commands (e.g., RELEASE_MEM, EVENT_WRITE, DMA_DATA)
        Only include fields with explicit names, skip undocumented dwords.
        Values are extracted from the field explanation line (e.g., "FIELD_NAME <- 0xvalue")"""
        fields = []

        # Process all lines after the command header (line 0)
        for i in range(1, len(cmd_lines)):
            line = cmd_lines[i].strip()
            if not line:
                continue

            # Only process lines with explicit field names
            # Match patterns: "HEXVALUE  FIELDNAME", "HEXVALUE  FIELDNAME <- VALUE", or "FIELDNAME <- VALUE" (indented)
            dword_match = re.match(r'^\s*(?:([0-9a-fA-F]{8})\s{2,})?([A-Z][A-Z0-9_]+)\s*(?:<-\s*(.+))?$', line)
            if dword_match:
                field_name = dword_match.group(2)  # Field name
                explicit_value = dword_match.group(3)  # Value from "<- VALUE" part if present

                # Extract sub-fields (indented lines with "=")
                sub_fields = []
                j = i + 1
                while j < len(cmd_lines):
                    f_line = cmd_lines[j].strip()
                    if not f_line:
                        break
                    # Sub-field characteristics
                    if (re.match(r'^[A-Z][A-Z0-9_]+\s*=', f_line) and 
                        not re.match(r'^[0-9a-fA-F]{8}\s', f_line) and
                        not re.match(r'^c[0-9a-fA-F]{7}\s', f_line)):
                        field_match = re.match(r'^([A-Z0-9_]+)\s*=\s*(.+)$', f_line)
                        if field_match:
                            raw_value = field_match.group(2).strip()
                            # Clean numeric suffixes but preserve meaningful text
                            cleaned_value = re.sub(r'\s*\([^)]*\)\s*', '', raw_value)
                            # Only remove standalone numbers if they're the ONLY content
                            if re.match(r'^\d+$', cleaned_value.strip()):
                                cleaned_value = raw_value  # Keep original for numeric values

                            sub_fields.append({
                                'name': field_match.group(1),
                                'value': cleaned_value
                            })
                            j += 1
                            continue
                    break

                # Use the explicit value from the explanation line, or empty if not provided
                display_value = explicit_value.strip() if explicit_value else ""

                fields.append({
                    'name': field_name,
                    'value': display_value,
                    'sub_fields': sub_fields
                })

        return fields

    def get_state_for_draw(self, ib_index, draw_index):
        """Get complete state for specified draw in specified IB (including all accumulated registers)"""
        if ib_index >= len(self.ibs):
            return []

        items = self.ibs[ib_index]['items']
        graphics_state = {}
        compute_state = {}
        current_draw_idx = 0

        for item in items:
            if item['type'] == 'draw':
                # First accumulate registers from current draw
                for reg in item.get('state_regs', []):
                    if reg.get('reg_name'):
                        if reg['reg_name'].startswith('COMPUTE_'):
                            compute_state[reg['reg_name']] = reg
                        else:
                            graphics_state[reg['reg_name']] = reg

                # Then check if this is the target draw
                if current_draw_idx == draw_index:
                    if item['is_compute']:
                        return list(compute_state.values())
                    else:
                        return list(graphics_state.values())
                current_draw_idx += 1

        return []


class DiffWindow:
    def __init__(self, parent, draw_idx_label, ib1_name, ib2_name, state1, state2):
        self.window = Toplevel(parent)
        self.window.title(f"Draw Comparison: {draw_idx_label}")
        self.window.geometry("1000x700")

        self.draw_idx_label = draw_idx_label
        self.ib1_name = ib1_name
        self.ib2_name = ib2_name
        self.state1 = state1
        self.state2 = state2
        self.filter_mode = 'all_diff'

        self._create_widgets()
        self._compare_states()

    def _create_widgets(self):
        ctrl_frame = ttk.Frame(self.window)
        ctrl_frame.pack(fill=tk.X, padx=5, pady=5)

        ttk.Label(ctrl_frame, text=f"Comparison: {self.draw_idx_label}").pack(side=tk.LEFT, padx=5)

        filter_frame = ttk.Frame(ctrl_frame)
        filter_frame.pack(side=tk.RIGHT)

        # Restore original button color styles
        style = ttk.Style()
        style.configure("Yellow.TButton", background="#fff3cd", foreground="#856404")
        style.configure("Blue.TButton", background="#d1ecf1", foreground="#0c5460")
        style.configure("Green.TButton", background="#d4edda", foreground="#155724")

        ttk.Button(filter_frame, text="All Differences", width=15,
                  command=lambda: self._set_filter('all_diff')).pack(side=tk.LEFT, padx=2)
        ttk.Button(filter_frame, text="Value Diff", width=12, style="Yellow.TButton",
                  command=lambda: self._set_filter('diff_val')).pack(side=tk.LEFT, padx=2)
        ttk.Button(filter_frame, text="IB1 Only", width=12, style="Blue.TButton",
                  command=lambda: self._set_filter('only_ib1')).pack(side=tk.LEFT, padx=2)
        ttk.Button(filter_frame, text="IB2 Only", width=12, style="Green.TButton",
                  command=lambda: self._set_filter('only_ib2')).pack(side=tk.LEFT, padx=2)

        tree_frame = ttk.Frame(self.window)
        tree_frame.pack(fill=tk.BOTH, expand=True, padx=5, pady=5)

        columns = ("ib1_value", "ib2_value")
        self.tree = ttk.Treeview(tree_frame, columns=columns, show="tree headings")
        self.tree.heading("#0", text="Register / Field")
        self.tree.heading("ib1_value", text="IB1")
        self.tree.heading("ib2_value", text="IB2")
        self.tree.column("#0", width=350, minwidth=200, stretch=tk.NO)
        self.tree.column("ib1_value", width=250, minwidth=150, anchor=tk.W)
        self.tree.column("ib2_value", width=250, minwidth=150, anchor=tk.W)

        vsb = ttk.Scrollbar(tree_frame, orient="vertical", command=self.tree.yview)
        hsb = ttk.Scrollbar(tree_frame, orient="horizontal", command=self.tree.xview)
        self.tree.configure(yscrollcommand=vsb.set, xscrollcommand=hsb.set)

        self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        vsb.pack(side=tk.RIGHT, fill=tk.Y)
        hsb.pack(side=tk.BOTTOM, fill=tk.X)

        # Restore original color scheme
        self.tree.tag_configure("diff_val", background="#fff3cd", foreground="#856404")  # Yellow - value differs
        self.tree.tag_configure("only_ib1", background="#d1ecf1", foreground="#0c5460")   # Blue - IB1 only
        self.tree.tag_configure("only_ib2", background="#d4edda", foreground="#155724")   # Green - IB2 only

        # Field colors inherit parent register type
        self.tree.tag_configure("field_context", background="#bbdefb", foreground="#0d47a1")     # CONTEXT field - dark blue
        self.tree.tag_configure("field_shader", background="#c8e6c9", foreground="#1b5e20")      # SHADER field - dark green
        self.tree.tag_configure("field_uconfig", background="#fff9c4", foreground="#f57f17")     # UCONFIG field - dark yellow
        self.tree.tag_configure("field_other", background="#e0e0e0", foreground="#212121")       # OTHER field - dark gray
        self.tree.tag_configure("field_diff", background="#ffe0b2", foreground="#e65100")        # Diff field - orange

        # Enable copy support (pure tkinter)
        self.tree.bind('<Control-c>', self._copy_name_shortcut)
        self.tree.bind('<Control-C>', self._copy_name_shortcut)  # Windows compatibility
        self.tree.bind('<Control-Shift-C>', self._copy_value_shortcut)
        self.tree.bind('<Control-Shift-c>', self._copy_value_shortcut)  # Also bind lowercase
        self.tree.bind('<Button-1>', lambda e: self.tree.focus_set())  # Ensure focus for shortcuts
        self.tree.bind('<Button-3>', self._show_context_menu)

        # Context menu for cell-level copying (NO "Copy Full Row")
        self.context_menu = Menu(self.tree, tearoff=0)
        self.context_menu.add_command(label="Copy Name", command=self._copy_name)
        self.context_menu.add_command(label="Copy Value (IB1)", command=lambda: self._copy_value(0))
        self.context_menu.add_command(label="Copy Value (IB2)", command=lambda: self._copy_value(1))

        self.last_clicked_item = None

    def _show_context_menu(self, event):
        """Show context menu for cell-level copying"""
        item = self.tree.identify_row(event.y)

        if item:
            self.tree.selection_set(item)
            self.last_clicked_item = item
            self.context_menu.post(event.x_root, event.y_root)
        else:
            self.last_clicked_item = None

    def _copy_to_clipboard(self, content):
        """Pure tkinter clipboard copy - strip whitespace"""
        try:
            self.window.clipboard_clear()
            self.window.clipboard_append(content.strip())  # Strip whitespace
            self.window.update()
        except tk.TclError:
            pass

    def _get_selected_item(self):
        """Get the actually selected item (not parent)"""
        if self.last_clicked_item:
            return self.last_clicked_item
        selection = self.tree.selection()
        return selection[0] if selection else None

    def _copy_name(self):
        """Copy only the name/text column (#0)"""
        item = self._get_selected_item()
        if not item:
            return

        text = self.tree.item(item, 'text').strip()  # Strip whitespace
        # Remove leading spaces used for indentation in fields
        text = text.lstrip()
        self._copy_to_clipboard(text)

    def _copy_value(self, col_index):
        """Copy only the value from specified column (0=ib1_value, 1=ib2_value)"""
        item = self._get_selected_item()
        if not item:
            return

        values = self.tree.item(item, 'values')
        if col_index < len(values):
            self._copy_to_clipboard(values[col_index])

    def _copy_name_shortcut(self, event):
        """Ctrl+C: copy name of selected item"""
        self._copy_name()
        return "break"  # Prevent event propagation

    def _copy_value_shortcut(self, event):
        """Ctrl+Shift+C: copy first value column"""
        self._copy_value(0)
        return "break"  # Prevent event propagation

    def _set_filter(self, mode):
        self.filter_mode = mode
        self._compare_states()

    def _compare_states(self):
        self.tree.delete(*self.tree.get_children())

        # Build register map
        def build_reg_map(state):
            reg_map = {}
            for cmd in state:
                if cmd.get('is_register') and cmd.get('reg_name'):
                    reg_name = cmd['reg_name']
                    reg_map[reg_name] = cmd
            return reg_map

        regs1 = build_reg_map(self.state1)
        regs2 = build_reg_map(self.state2)

        all_regs = set(regs1.keys()) | set(regs2.keys())
        sorted_regs = sorted(all_regs)

        stats = {'diff_val': 0, 'only_ib1': 0, 'only_ib2': 0}

        for reg_name in sorted_regs:
            cmd1 = regs1.get(reg_name)
            cmd2 = regs2.get(reg_name)

            if cmd1 and cmd2:
                if cmd1['value'] != cmd2['value'] or self._fields_differ(cmd1, cmd2):
                    diff_type = 'diff_val'
                    stats['diff_val'] += 1
                else:
                    continue  # Identical, skip
            elif cmd1:
                diff_type = 'only_ib1'
                stats['only_ib1'] += 1
            else:
                diff_type = 'only_ib2'
                stats['only_ib2'] += 1

            if self.filter_mode != 'all_diff' and diff_type != self.filter_mode:
                continue

            self._insert_register_node(reg_name, cmd1, cmd2, diff_type)

        total = stats['diff_val'] + stats['only_ib1'] + stats['only_ib2']
        self.window.title(f"Draw Comparison: {self.draw_idx_label} ({total} differences)")

    def _fields_differ(self, cmd1, cmd2):
        """Check if fields differ between two registers"""
        fields1 = {f['name']: f['value'] for f in cmd1.get('fields', [])}
        fields2 = {f['name']: f['value'] for f in cmd2.get('fields', [])}

        all_names = set(fields1.keys()) | set(fields2.keys())
        for name in all_names:
            if fields1.get(name) != fields2.get(name):
                return True
        return False

    def _insert_register_node(self, reg_name, cmd1, cmd2, diff_type):
        """Insert register node - strictly restore original behavior"""
        val1 = f"0x{cmd1['value']}" if cmd1 else "N/A"
        val2 = f"0x{cmd2['value']}" if cmd2 else "N/A"

        # Value Diff expanded by default, Only types collapsed
        open_state = (diff_type == 'diff_val')

        reg_id = self.tree.insert(
            "", "end",
            text=reg_name,
            values=(val1, val2),
            tags=(diff_type,),
            open=open_state
        )

        if diff_type == 'only_ib1' and cmd1 and cmd1.get('fields'):
            field_tag = f"field_{cmd1.get('tag', 'other')}"
            for field in cmd1['fields']:
                self.tree.insert(
                    reg_id, "end",
                    text=f"  {field['name']}",
                    values=(field['value'], "N/A"),
                    tags=(field_tag,)
                )

        elif diff_type == 'only_ib2' and cmd2 and cmd2.get('fields'):
            field_tag = f"field_{cmd2.get('tag', 'other')}"
            for field in cmd2['fields']:
                self.tree.insert(
                    reg_id, "end",
                    text=f"  {field['name']}",
                    values=("N/A", field['value']),
                    tags=(field_tag,)
                )

        elif diff_type == 'diff_val' and cmd1 and cmd2:
            # Show only differing fields
            fields1 = {f['name']: f['value'] for f in cmd1.get('fields', [])}
            fields2 = {f['name']: f['value'] for f in cmd2.get('fields', [])}
            all_fields = set(fields1.keys()) | set(fields2.keys())

            for fname in sorted(all_fields):
                v1 = fields1.get(fname, "N/A")
                v2 = fields2.get(fname, "N/A")
                if v1 != v2:  # Only show differing fields
                    tag = "field_diff"
                    self.tree.insert(
                        reg_id, "end",
                        text=f"  {fname}",
                        values=(v1, v2),
                        tags=(tag,)
                    )


class IBAnalyzerApp:
    def __init__(self, root):
        self.root = root
        self.root.title("AMD GPU IB Comparator")
        self.root.geometry("1400x800")

        self.ib1 = None
        self.ib2 = None
        self.ib1_name = None
        self.ib2_name = None

        self._create_widgets()

    def _create_widgets(self):
        ctrl_frame = ttk.Frame(self.root)
        ctrl_frame.pack(fill=tk.X, padx=5, pady=5)

        ttk.Button(ctrl_frame, text="Open IB1", 
                  command=lambda: self.load_ib(1)).pack(side=tk.LEFT, padx=5)
        ttk.Button(ctrl_frame, text="Open IB2", 
                  command=lambda: self.load_ib(2)).pack(side=tk.LEFT, padx=5)
        ttk.Button(ctrl_frame, text="Compare Selected Draw", 
                  command=self.compare_selected_draws).pack(side=tk.LEFT, padx=15)

        self.status_label = ttk.Label(ctrl_frame, text="Ready - Load IB files to start")
        self.status_label.pack(side=tk.RIGHT, padx=10)

        # Create left/right panels
        main_pane = ttk.PanedWindow(self.root, orient=tk.HORIZONTAL)
        main_pane.pack(fill=tk.BOTH, expand=True, padx=5, pady=5)

        # Left panel - IB1
        left_frame = ttk.Frame(main_pane)
        main_pane.add(left_frame, weight=1)

        legend_frame_ib1 = ttk.Frame(left_frame)
        legend_frame_ib1.pack(fill=tk.X, padx=5, pady=2)
        ttk.Label(legend_frame_ib1, text="IB1", font=('Arial', 10, 'bold')).pack(side=tk.LEFT)
        self._create_legend(legend_frame_ib1)

        self.tree_ib1 = self._create_treeview(left_frame)

        # Right panel - IB2
        right_frame = ttk.Frame(main_pane)
        main_pane.add(right_frame, weight=1)

        legend_frame_ib2 = ttk.Frame(right_frame)
        legend_frame_ib2.pack(fill=tk.X, padx=5, pady=2)
        ttk.Label(legend_frame_ib2, text="IB2", font=('Arial', 10, 'bold')).pack(side=tk.LEFT)
        self._create_legend(legend_frame_ib2)

        self.tree_ib2 = self._create_treeview(right_frame)

    def _create_legend(self, parent):
        """Create color legend"""
        legend = ttk.Frame(parent)
        legend.pack(side=tk.LEFT, padx=20)

        canvas_ctx = tk.Canvas(legend, width=15, height=15, bg="#e3f2fd", highlightthickness=0)
        canvas_ctx.pack(side=tk.LEFT, padx=(10, 2))
        ttk.Label(legend, text="CONTEXT", font=('Arial', 8)).pack(side=tk.LEFT, padx=(0, 10))

        canvas_ush = tk.Canvas(legend, width=15, height=15, bg="#e8f5e9", highlightthickness=0)
        canvas_ush.pack(side=tk.LEFT, padx=(5, 2))
        ttk.Label(legend, text="SHADER", font=('Arial', 8)).pack(side=tk.LEFT, padx=(0, 10))

        canvas_ucfg = tk.Canvas(legend, width=15, height=15, bg="#fff8e1", highlightthickness=0)
        canvas_ucfg.pack(side=tk.LEFT, padx=(5, 2))
        ttk.Label(legend, text="UCONFIG", font=('Arial', 8)).pack(side=tk.LEFT, padx=(0, 10))

        canvas_draw = tk.Canvas(legend, width=15, height=15, bg="#ffebee", highlightthickness=0)
        canvas_draw.pack(side=tk.LEFT, padx=(5, 2))
        ttk.Label(legend, text="DRAW", font=('Arial', 8)).pack(side=tk.LEFT, padx=(0, 10))

    def _create_treeview(self, parent):
        """Create optimized treeview - only two columns"""
        frame = ttk.Frame(parent)
        frame.pack(fill=tk.BOTH, expand=True)

        tree = ttk.Treeview(frame, columns=("value",), show="tree headings")
        tree.heading("#0", text="Register / Command")
        tree.heading("value", text="Value")
        tree.column("#0", width=450, stretch=tk.NO)
        tree.column("value", width=180, anchor=tk.W)

        vsb = ttk.Scrollbar(frame, orient="vertical", command=tree.yview)
        hsb = ttk.Scrollbar(frame, orient="horizontal", command=tree.xview)
        tree.configure(yscrollcommand=vsb.set, xscrollcommand=hsb.set)

        tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        vsb.pack(side=tk.RIGHT, fill=tk.Y)
        hsb.pack(side=tk.BOTTOM, fill=tk.X)

        # Color configuration
        tree.tag_configure("context", background="#e3f2fd")    # Light blue - CONTEXT
        tree.tag_configure("shader", background="#e8f5e9")    # Light green - SHADER
        tree.tag_configure("uconfig", background="#fff8e1")   # Light yellow - UCONFIG
        tree.tag_configure("other", background="#f5f5f5")     # Light gray - OTHER
        tree.tag_configure("field_context", background="#bbdefb", foreground="#0d47a1")
        tree.tag_configure("field_shader", background="#c8e6c9", foreground="#1b5e20")
        tree.tag_configure("field_uconfig", background="#fff9c4", foreground="#f57f17")
        tree.tag_configure("field_other", background="#e0e0e0", foreground="#212121")
        tree.tag_configure("draw", background="#ffebee")      # Light red - DRAW
        tree.tag_configure("cmd_field", foreground="#546e7a")  # Blue-gray text

        # Enable precise copying via shortcuts and right-click
        tree.bind('<Control-c>', self._copy_tree_name_shortcut)
        tree.bind('<Control-C>', self._copy_tree_name_shortcut)  # Windows compatibility
        tree.bind('<Control-Shift-C>', self._copy_tree_value_shortcut)
        tree.bind('<Control-Shift-c>', self._copy_tree_value_shortcut)  # Also bind lowercase
        tree.bind('<Button-1>', lambda e: tree.focus_set())  # Ensure focus for shortcuts
        tree.bind('<Button-3>', self._show_tree_context_menu)

        # Context menu for cell-level copying (NO "Copy Full Row")
        context_menu = Menu(tree, tearoff=0)
        context_menu.add_command(label="Copy Name", command=lambda t=tree: self._copy_tree_name(t))
        context_menu.add_command(label="Copy Value", command=lambda t=tree: self._copy_tree_value(t))
        tree.context_menu = context_menu  # Attach to tree for access in callbacks

        return tree

    def _show_tree_context_menu(self, event):
        """Show context menu for cell-level copying in main treeview"""
        tree = event.widget
        item = tree.identify_row(event.y)

        if item:
            tree.selection_set(item)
            tree.clicked_item = item
            tree.context_menu.post(event.x_root, event.y_root)
        else:
            tree.clicked_item = None

    def _copy_to_clipboard(self, content):
        """Pure tkinter clipboard copy - strip whitespace"""
        try:
            self.root.clipboard_clear()
            self.root.clipboard_append(content.strip())  # Strip all whitespace
            self.root.update()
        except tk.TclError:
            pass

    def _get_tree_selected_item(self, tree):
        """Get the actually selected item (not parent)"""
        if hasattr(tree, 'clicked_item') and tree.clicked_item:
            return tree.clicked_item
        selection = tree.selection()
        return selection[0] if selection else None

    def _copy_tree_name(self, tree):
        """Copy only the name/text column (#0) - stripped"""
        item = self._get_tree_selected_item(tree)
        if not item:
            return

        # Get text of CURRENT item, not parent
        text = tree.item(item, 'text').strip()
        # Remove leading spaces used for indentation in fields
        text = text.lstrip()
        self._copy_to_clipboard(text)

    def _copy_tree_value(self, tree):
        """Copy only the value column"""
        item = self._get_tree_selected_item(tree)
        if not item:
            return

        values = tree.item(item, 'values')
        if values:
            self._copy_to_clipboard(values[0])

    def _copy_tree_name_shortcut(self, event):
        """Ctrl+C: copy name of selected item (current row only)"""
        tree = event.widget
        self._copy_tree_name(tree)
        return "break"

    def _copy_tree_value_shortcut(self, event):
        """Ctrl+Shift+C: copy value of selected item"""
        tree = event.widget
        self._copy_tree_value(tree)
        return "break"

    def load_ib(self, idx):
        """Load IB file"""
        initial_dir = Path.cwd()
        if idx == 1 and self.ib2_name:
            initial_dir = Path(self.ib2_name).parent
        elif idx == 2 and self.ib1_name:
            initial_dir = Path(self.ib1_name).parent

        path = filedialog.askopenfilename(
            title=f"Select IB{idx} File",
            initialdir=initial_dir,
            filetypes=[("IB Files", "*.ib"), ("All Files", "*.*")]
        )

        if not path:
            return

        try:
            parser = IBParser(path)

            if not parser.ibs:
                messagebox.showwarning("Warning", f"No IBs found in {Path(path).name}.")
                return

            if idx == 1:
                self.ib1 = parser
                self.ib1_name = Path(path).name
                self._populate_tree(self.tree_ib1, parser, "ib1")
            else:
                self.ib2 = parser
                self.ib2_name = Path(path).name
                self._populate_tree(self.tree_ib2, parser, "ib2")

            # Count actual draw commands (not all items are draws)
            actual_draws_ib1 = 0
            if self.ib1:
                for ib in self.ib1.ibs:
                    actual_draws_ib1 += sum(1 for item in ib['items'] if item['type'] == 'draw')

            actual_draws_ib2 = 0
            if self.ib2:
                for ib in self.ib2.ibs:
                    actual_draws_ib2 += sum(1 for item in ib['items'] if item['type'] == 'draw')

            # Update status label with correct counts
            if self.ib1 and self.ib2:
                status_text = f"✓ IB1: {self.ib1_name} ({actual_draws_ib1} draws in {len(self.ib1.ibs)} IBs) | IB2: {self.ib2_name} ({actual_draws_ib2} draws in {len(self.ib2.ibs)} IBs)"
            elif self.ib1:
                status_text = f"✓ IB1: {self.ib1_name} ({actual_draws_ib1} draws in {len(self.ib1.ibs)} IBs) | IB2: Not loaded"
            elif self.ib2:
                status_text = f"IB1: Not loaded | ✓ IB2: {self.ib2_name} ({actual_draws_ib2} draws in {len(self.ib2.ibs)} IBs)"
            else:
                status_text = "Ready - Load IB files to start"

            self.status_label.config(text=status_text)
            # NOTE: No auto-expansion of IBs - all remain collapsed by default

        except Exception as e:
            error_msg = f"File: {path}\nError: {str(e)}\nTraceback:\n{traceback.format_exc()}"
            messagebox.showerror("Parse Error", error_msg)
            return

    def _populate_tree(self, tree, parser, prefix):
        """Populate treeview with IB hierarchy - all IBs default collapsed"""
        tree.delete(*tree.get_children())

        # Create top-level IB nodes with actual names
        for ib_idx, ib_data in enumerate(parser.ibs):
            ib_id = tree.insert(
                "", "end",
                iid=f"{prefix}_ib_{ib_idx}",
                text=ib_data['name'],  # Clean name like "GFX IB" or "Main IB (GFX)"
                open=False  # ALL IBs default collapsed
            )

            # Populate IB with commands/draws
            cmd_idx = 0
            for item in ib_data['items']:
                if item['type'] == 'draw':
                    # Draw node inside IB
                    draw_type = item['draw_cmd']['cmd_type'] if item.get('draw_cmd') else 'UNKNOWN'
                    draw_label = f"Draw #{item['draw_index']} ({draw_type})"
                    if item['is_compute']:
                        draw_label += " [COMPUTE]"

                    draw_id = tree.insert(
                        ib_id, "end",
                        iid=f"{prefix}_draw_{ib_idx}_{item['draw_index']}",
                        text=draw_label,
                        tags=("draw",),
                        open=False
                    )

                    # Second-level nodes: Registers (sorted by name)
                    sorted_regs = sorted(item['state_regs'], key=lambda x: x.get('reg_name', ''))
                    for reg in sorted_regs:
                        reg_id = tree.insert(
                            draw_id, "end",
                            text=reg['reg_name'],
                            values=(f"0x{reg['value']}",),
                            tags=(reg['tag'],),
                            open=False
                        )

                        # Register fields (inherit parent register color)
                        if reg['fields']:
                            field_tag = f"field_{reg['tag']}"
                            for field in reg['fields']:
                                tree.insert(
                                    reg_id, "end",
                                    text=f"  {field['name']}",
                                    values=(field['value'],),
                                    tags=(field_tag,)
                                )

                    # Second-level nodes: Draw command parameters
                    if item.get('draw_cmd'):
                        draw_cmd = item['draw_cmd']
                        cmd_id = tree.insert(
                            draw_id, "end",
                            text=f"→ {draw_cmd['cmd_type']}",
                            values=("",),
                            tags=("draw",),
                            open=False
                        )

                        # Add dword fields - PURE NAME ONLY
                        for field in draw_cmd.get('fields', []):
                            field_id = tree.insert(
                                cmd_id, "end",
                                text=field['name'],  # Pure field name
                                values=(field['value'],),
                                tags=("cmd_field",),
                                open=False
                            )
                            for sub in field['sub_fields']:
                                tree.insert(
                                    field_id, "end",
                                    text=f"  {sub['name']}",
                                    values=(sub['value'],),
                                    tags=("cmd_field",)
                                )

                else:  # top_cmd - other commands
                    # Command node inside IB
                    cmd_id = tree.insert(
                        ib_id, "end",
                        iid=f"{prefix}_cmd_{ib_idx}_{cmd_idx}",
                        text=item['cmd_type'],
                        values=("",),
                        open=False  # Collapsed by default
                    )
                    cmd_idx += 1

                    # Command dword fields - PURE NAME ONLY
                    for field in item.get('fields', []):
                        field_id = tree.insert(
                            cmd_id, "end",
                            text=field['name'],  # Pure field name
                            values=(field['value'],),
                            tags=("cmd_field",),
                            open=False
                        )
                        for sub in field['sub_fields']:
                            tree.insert(
                                field_id, "end",
                                text=f"  {sub['name']}",
                                values=(sub['value'],),
                                tags=("cmd_field",)
                            )

    def compare_selected_draws(self):
        """Compare selected Draws - restore full comparison interface"""
        if not self.ib1 or not self.ib2:
            messagebox.showinfo("Info", "Please load both IB files first.")
            return

        sel_ib1 = self.tree_ib1.selection()
        sel_ib2 = self.tree_ib2.selection()

        if not sel_ib1 or not sel_ib2:
            messagebox.showinfo("Info", "Select a Draw node in both trees first")
            return

        ib1_iid = sel_ib1[0]
        ib2_iid = sel_ib2[0]

        # Verify selections are Draw nodes
        if not ib1_iid.startswith('ib1_draw_') or not ib2_iid.startswith('ib2_draw_'):
            messagebox.showinfo("Info", "Please select a Draw node (top-level item starting with 'Draw #')")
            return

        try:
            # Parse IB and draw indices from iid: "ib1_draw_{ib_idx}_{draw_idx}"
            ib1_parts = ib1_iid.split('_')
            ib_idx_ib1 = int(ib1_parts[2])
            draw_idx_ib1 = int(ib1_parts[3])

            ib2_parts = ib2_iid.split('_')
            ib_idx_ib2 = int(ib2_parts[2])
            draw_idx_ib2 = int(ib2_parts[3])

            # Get complete state for each draw
            state1 = self.ib1.get_state_for_draw(ib_idx_ib1, draw_idx_ib1)
            state2 = self.ib2.get_state_for_draw(ib_idx_ib2, draw_idx_ib2)

            # Open full comparison window with generic IB labels
            DiffWindow(
                self.root,
                f"IB1:{ib_idx_ib1}#{draw_idx_ib1} vs IB2:{ib_idx_ib2}#{draw_idx_ib2}",
                self.ib1_name,
                self.ib2_name,
                state1,
                state2
            )

        except Exception as e:
            messagebox.showerror("Error", f"Comparison failed:\n{str(e)}\n{traceback.format_exc()}")


if __name__ == "__main__":
    root = tk.Tk()
    app = IBAnalyzerApp(root)  # Fixed: IBAnalyzerApp takes root as argument, not additional args
    root.mainloop()