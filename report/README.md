# Midterm Written Report

Two-page progress report for Advanced Computer Graphics 2026
(SIGGRAPH / ACM article template).

## Compile

1. Create a new project on Overleaf and upload `midterm_report.tex`
   plus the `figures/` folder (or compile locally with pdfLaTeX;
   the document uses the `acmart` class, which Overleaf provides).
2. Compiler: pdfLaTeX.

## Before submission

- Fill in your real name in the `\author{...}` block (and add a
  second author block if this becomes a team of two).
- If the document runs past two pages on your Overleaf setup,
  shrink Figure 2 (`width=0.6\linewidth`) or drop it; the schedule
  table can also move to a full-width `table*` if needed.
- The denoiser A/B validation render was still running at draft
  time; if it lands in time, swap
  `figures/greenhouse_final.jpg` for the denoised version.

## Contents

- `midterm_report.tex` - the report source
- `figures/greenhouse_final.jpg` - headline render (960x540, 288 spp)
- `figures/volume_test.jpg` - inhomogeneous volume + emission test
