#include "Engine/Systems/Scene/SceneCatalog.h"
#include "Engine/Systems/Scene/SceneId.h"
#include "Tests/Framework/Test.h"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

namespace
{

	Engine::SceneCatalog::Factory MakeNullSceneFactory()
	{
		return [](const std::string&)
		{
			return std::shared_ptr<Engine::Scene>{};
		};
	}

}

SWIM_TEST("Scene.SceneCatalog", "RegistrationPreservesDeclarationOrder")
{
	Engine::SceneCatalog catalog;
	catalog.Register("Harbour", MakeNullSceneFactory());
	catalog.Register("LightingTest", MakeNullSceneFactory());

	SWIM_CHECK(catalog.Contains("Harbour"));
	SWIM_CHECK(catalog.Contains("LightingTest"));
	SWIM_CHECK(!catalog.Contains("Missing"));
	SWIM_REQUIRE(catalog.GetDescriptors().size() == 2);
	SWIM_CHECK_EQUAL(catalog.GetDescriptors()[0].Name, std::string("Harbour"));
	SWIM_CHECK_EQUAL(catalog.GetDescriptors()[1].Name, std::string("LightingTest"));
}

SWIM_TEST("Scene.SceneCatalog", "InvalidRegistrationsAreRejectedByType")
{
	Engine::SceneCatalog catalog;
	catalog.Register("Harbour", MakeNullSceneFactory());

	SWIM_CHECK_THROWS(catalog.Register("Harbour", MakeNullSceneFactory()), std::runtime_error);
	SWIM_CHECK_THROWS(catalog.Register("", MakeNullSceneFactory()), std::invalid_argument);
}

SWIM_TEST("Scene.SceneId", "DefaultConstructedIdentityIsInvalid")
{
	Engine::SceneId invalidId;
	SWIM_CHECK(!invalidId.IsValid());
	SWIM_CHECK(!static_cast<bool>(invalidId));
}
