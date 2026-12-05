#include <Animation/Runtime/AnimationInstanceProxy.h>

namespace PigeonEngine
{

	void FAnimInstanceProxy::Unbind()
	{
		Binding.Unbind();
		BoneContainer.Reset();
		Graph.SetBoneNum(0);
		Parameters.Reset();
	}

}
