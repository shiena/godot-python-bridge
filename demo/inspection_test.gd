extends SceneTree

func _initialize():
	quit(1)
	var py := PythonBridge.new()
	assert(py.execute("""
class Example:
    'Example class.'
    _hidden = True
    label: str
    class Nested:
        pass
    def __init__(self, scale: float = 1.0):
        self.scale = scale
    @property
    def result(self):
        raise AssertionError('unexpected property read')
    def process(self, x: 'Input', /, *, limit: int = 10) -> bool:
        'Check input.'
        return x < limit
"""))
	var cls := py.evaluate_object("Example")
	assert(cls.is_python_class() and not cls.is_module())
	assert(cls.get_classes()[0].name == "Nested")
	assert(cls.get_methods()[0].name == "process")
	assert(cls.get_members().size() == 3)
	var info := cls.describe()
	assert(info.properties[0].name == "result" and info.annotations.label == "str")
	assert(info.signature.parameters[0].default == "1.0")
	assert(info.methods[0].signature.parameters[0].name == "self")
	var method := py.evaluate_object("Example().process")
	assert(method.get_docstring() == "Check input.")
	assert(method.get_annotations().x == "Input")
	var sig := method.get_signature()
	assert(sig.available and sig.return_annotation == "bool")
	assert(sig.parameters.size() == 2 and sig.parameters[0].kind == "POSITIONAL_ONLY")
	assert(sig.parameters[1].kind == "KEYWORD_ONLY" and sig.parameters[1].default == "10")
	assert(not py.evaluate_object("dict").get_signature().available)
	var module := py.import_module("math")
	assert(module.is_module() and not module.is_python_class())
	assert(module.get_attr("sqrt").get_signature().parameters.size() == 1)
	print("PASS introspection")
	quit(0)
