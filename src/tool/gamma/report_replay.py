#!/usr/bin/env python3

# Copyright © 2026 Valve Corporation
# SPDX-License-Identifier: MIT

import csv
import sys
import math
import os

COLOR_RED = '\033[31m'
COLOR_GREEN = '\033[32m'
COLOR_RESET = '\033[0m'

def uncertain_number_to_str(x, u):
   if u == 0:
      return f'{x:.1f}'

   digits = max(1 - math.floor(math.log10(u)), 0)
   uncertainty_digits = math.floor(u * 10**digits)
   return '{:.{digits}f}({:.0f})'.format(x, uncertainty_digits, digits=digits)

before = dict()
after = dict()

for (dst, file) in [(before, sys.argv[1]), (after, sys.argv[2])]:
   with open(file) as file:
      reader = csv.reader(file, delimiter=',')
      col_dict = dict()
      for row in reader:
         # We assume that the header always starts with Filename
         if row[0] == 'Filename':
            for i in range(len(row)):
               col_dict[row[i]] = i

            continue

         selector = (os.path.basename(os.path.splitext(row[col_dict['Filename']])[0]), int(row[col_dict['ASIndex']]))
         if selector not in dst:
            dst[selector] = dict()
            for col_name in col_dict.keys():
               if col_name not in {'Filename', 'ASIndex', 'Run'}:
                  dst[selector][col_name] = []

         for stat in dst[selector].keys():
            dst[selector][stat].append(float(row[col_dict[stat]]))

if not before:
    print("Could not open first measurements file!")
    exit(1)
if not after:
    print("Could not open second measurements file!")
    exit(1)

class Cell:
   def __init__(self, text, width, color):
      self.text = text
      self.width = width
      self.color = color

class Table:
   def __init__(self, padding=1):
      self.rows = []
      self.padding = ' ' * padding

   def add(self, text, width=1, row=-1, color=''):
      self.rows[row].append(Cell(self.padding + text + self.padding, width, color))
      return self

   def next_row(self):
      self.rows.append([])
      return self

   def hline(self):
      self.rows.append(None)
      return self

   def vline(self, row=-1):
      self.rows[row].append(Cell('|', 1, ''))
      return self

   def print(self):
      column_widths = []
      for row in self.rows:
         if not row:
            continue

         column_index = 0
         for cell in row:
            for i in range(len(column_widths), column_index + cell.width):
               column_widths.append(0)
            if cell.width == 1:
               column_widths[column_index] = max(column_widths[column_index], len(cell.text))
            column_index += cell.width

      for row in self.rows:
         if not row:
            continue

         column_index = 0
         for cell in row:
            last_width = len(cell.text)
            for i in range(cell.width - 1):
               last_width -= column_widths[column_index + i]
            column_widths[column_index + cell.width - 1] = max(column_widths[column_index + cell.width - 1], last_width)
            column_index += cell.width

      total_width = 0
      for width in column_widths:
         total_width += width

      canonicalized_rows = []

      for row_index in range(len(self.rows)):
         row = self.rows[row_index]
         if row:
            padded_row = []

            column_index = 0
            for cell in row:
               padded_cell = cell.color + cell.text + COLOR_RESET
               cell_character_width = 0
               for i in range(cell.width):
                  cell_character_width += column_widths[column_index]
                  column_index += 1

               if len(cell.text) < cell_character_width:
                  padded_cell = padded_cell + (' ' * (cell_character_width - len(cell.text)))

               padded_row.append(padded_cell)

            canonicalized_rows.append(padded_row)
            continue

         row = []

         neighbor_row_indices = []
         if row_index > 0:
            neighbor_row_indices.append(row_index - 1)
         if row_index + 1 < len(self.rows):
            neighbor_row_indices.append(row_index + 1)

         hline = ['-' for i in range(total_width)]

         for neighbor_row_index in neighbor_row_indices:
            char_index = 0
            column_index = 0
            for cell in self.rows[neighbor_row_index]:
               if cell.text == '|':
                  hline[char_index] = '+'
               for i in range(cell.width):
                  char_index += column_widths[column_index]
                  column_index += 1

         for column_index in range(len(column_widths)):
            has_vline = False
            if row_index > 0 and column_index < len(self.rows[row_index - 1]) and self.rows[row_index - 1][column_index].text == '|':
               has_vline = True
            elif row_index + 1 < len(self.rows) and column_index < len(self.rows[row_index + 1]) and self.rows[row_index + 1][column_index].text == '|':
               has_vline = True

            if has_vline:
               row.append('+')
               row.append('-' * (column_widths[column_index] - 1))
            else:
               row.append('-' * column_widths[column_index])

         canonicalized_rows.append(''.join(hline))

      for row in canonicalized_rows:
         for cell in row:
            print(cell, end='')
         print()

def compute_mean_stddev(measurements):
   if len(measurements) == 1:
      return (float(measurements[0]), 0.0)

   sum_measurements = 0.0
   for measurement in measurements:
       sum_measurements += float(measurement)
   mean = sum_measurements / len(measurements)
   sum_sq_deviations = 0.0
   for measurement in measurements:
       sum_sq_deviations += (measurement - mean)**2
   stddev = math.sqrt(sum_sq_deviations / len(measurements))
   return (mean, stddev)

def student_crit(ν):
    student_crits = [
        # val  # ν
        2.706, # 1
        4.303, # 2
        3.182, # 3
        2.776, # 4
        2.571, # 5
        2.447, # 6
        2.365, # 7
        2.306, # 8
        2.262, # 9
        2.228, # 10
        2.201, # 11
        2.179, # 12
        2.160, # 13
        2.145, # 14
        2.131, # 15
        2.120, # 16
        2.110, # 17
        2.101, # 18
        2.093, # 19
        2.086, # 20
        2.080, # 21
        2.074, # 22
        2.069, # 23
        2.064, # 24
        2.060, # 25
        2.056, # 26
        2.052, # 27
        2.048, # 28
        2.045, # 29
        2.042, # 30
        2.040, # 31
        2.037, # 32
        2.035, # 33
        2.032, # 34
        2.030, # 35
        2.028, # 36
        2.026, # 37
        2.024, # 38
        2.023, # 39
        2.021, # 40
        2.020, # 41
        2.018, # 42
        2.017, # 43
        2.015, # 44
        2.014, # 45
        2.013, # 46
        2.012, # 47
        2.011, # 48
        2.010, # 49
        2.009, # 50
        2.008, # 51
        2.007, # 52
        2.006, # 53
        2.005, # 54
        2.004, # 55
        2.003, # 56
        2.002, # 57
        2.002, # 58
        2.001, # 59
        2.000, # 60
        2.000, # 61
        1.999, # 62
        1.998, # 63
        1.998, # 64
        1.997, # 65
        1.997, # 66
        1.996, # 67
        1.995, # 68
        1.995, # 69
        1.994, # 70
        1.994, # 71
        1.993, # 72
        1.993, # 73
        1.993, # 74
        1.992, # 75
        1.992, # 76
        1.991, # 77
        1.991, # 78
        1.990, # 79
        1.990, # 80
        1.990, # 81
        1.989, # 82
        1.989, # 83
        1.989, # 84
        1.988, # 85
        1.988, # 86
        1.988, # 87
        1.987, # 88
        1.987, # 89
        1.987, # 90
        1.986, # 91
        1.986, # 92
        1.986, # 93
        1.986, # 94
        1.985, # 95
        1.985, # 96
        1.985, # 97
        1.984, # 98
        1.984, # 99
        1.984, # 100 and up
    ]
    if ν >= len(student_crits):
        return student_crits[len(student_crits) - 1]
    return student_crits[ν]

totals = dict()

class AccelStructRow:
   def __init__(self, filename, id):
      self.filename = filename
      self.id = id
      self.stats = []

class Stat:
   def __init__(self, before_avg, before_N, after_avg, after_N):
      self.before_avg = before_avg
      self.before_N = before_N
      self.after_avg = after_avg
      self.after_N = after_N
      self.change_pct = 0
      self.uncertainty_pct = 0

stats = []
rows = []

gather_header = True
for accel_struct in before.keys():
   if gather_header:
      gather_header = False
      for stat in before[accel_struct].keys():
         stats.append(stat)

   if accel_struct[0] not in totals:
      totals[accel_struct[0]] = dict()
      for stat in stats:
         totals[accel_struct[0]][stat] = [0, 0]

   row = AccelStructRow(accel_struct[0], accel_struct[1])
   affected = False
   for stat in stats:
      before_avg = compute_mean_stddev(before[accel_struct][stat])
      after_avg = compute_mean_stddev(after[accel_struct][stat])

      totals[accel_struct[0]][stat][0] = totals[accel_struct[0]][stat][0] + before_avg[0]
      totals[accel_struct[0]][stat][1] = totals[accel_struct[0]][stat][1] + after_avg[0]

      row.stats.append(Stat(before_avg, len(before[accel_struct][stat]), after_avg, len(after[accel_struct][stat])))

      if before_avg[0] != after_avg[0]:
         if stat != 'BuildTime':
            affected = True

   if affected:
      rows.append(row)

for row in rows:
   for stat in row.stats:
      # Variance in the measurement results comes from power management/submission timing
      # inconsistencies, which we can assume to be similar between two runs, so use the
      # pooled variance of the two runs to determine the uncertainty.
      dof = stat.before_N + stat.after_N - 2
   
      pooled_variance = (stat.before_N - 1) * stat.before_avg[1] + (stat.after_N - 1) * stat.after_avg[1]
      if dof > 0:
         pooled_variance /= dof
      pooled_variance = math.sqrt(pooled_variance)
   
      change = (stat.after_avg[0] - stat.before_avg[0])
      uncertainty = student_crit(dof) * (pooled_variance * math.sqrt(1.0 / stat.before_N + 1.0 / stat.after_N))
   
      if stat.before_avg[0] != 0:
         stat.change_pct = (stat.after_avg[0] / stat.before_avg[0] - 1) * 100
      if uncertainty != 0:
         stat.uncertainty_pct = (uncertainty / stat.before_avg[0]) * 100

for i in range(len(stats) - 1, -1, -1):
   affected = False
   for row in rows:
      if row.stats[i].change_pct != 0 or row.stats[i].uncertainty_pct != 0:
         affected = True
         break

   if affected:
      continue

   stats.pop(i)
   for row in rows:
      row.stats.pop(i)

results = Table()

results.hline()
results.next_row().vline().add('File name').vline().add('AS Index').vline()
for stat in stats:
   results.add(stat)
results.vline().hline()

for row in rows:
   results.next_row().vline().add(row.filename).vline().add(str(row.id)).vline()
   for stat in row.stats:
      color = ''
      if abs(stat.change_pct) > stat.uncertainty_pct:
         if stat.change_pct < 0:
            color = COLOR_GREEN
         else:
            color = COLOR_RED

      if stat.change_pct == 0 and stat.uncertainty_pct == 0:
         results.add('')
      else:
         results.add(('+' if stat.change_pct >= 0 else '') + uncertain_number_to_str(stat.change_pct, stat.uncertainty_pct) + "%", color=color)

   results.vline()

results.hline()

if len(rows) > 0:
   results.print()

total_results = Table()

print_header = True
for file in totals.keys():
   if print_header:
      print_header = False
      total_results.hline()
      total_results.next_row().vline().add('File name').vline()
      for stat in stats:
         total_results.add(stat)
      total_results.vline().hline()

   total_results.next_row().vline().add(file).vline()

   for stat in stats:
      if totals[file][stat][1] == totals[file][stat][0]:
         total_results.add('')
      else:
         change = totals[file][stat][1] / totals[file][stat][0] - 1
         color = ''
         if change < 0:
             color = COLOR_GREEN
         else:
             color = COLOR_RED
         total_results.add(f'{'+' if change >= 0 else ''}{change * 100:.1f}%', color=color)

   total_results.vline()

total_results.hline()

total_results.print()
