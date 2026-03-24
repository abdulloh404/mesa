py_mod = import('python')
py = py_mod.find_installation(pure: false)
py_dep = py.dependency()

torx_py_sources = files(
   '__init__.py',
   'backend.py',
   'exir_to_gallium.py',
   'fold_qdq_with_annotated_qparams_pass.py',
   'partitioner.py',
   'quantizer.py',
   'gallium.py',
)

py.install_sources(
  torx_py_sources,
  subdir: 'torx',
)
