#include "TestGameTypes.h"

void RegisterTestGameTypes(FTypeRegistry& Types)
{
	Types.RegisterEnum<ETestTeam>("TestTeam", {{"Red", ETestTeam::Red}, {"Blue", ETestTeam::Blue}});
	Types.RegisterComponent<FTestPlayerComponent>("TestPlayer", "A player of the test game")
		.Property<&FTestPlayerComponent::Title>("Title", "Shown above the player")
		.Property<&FTestPlayerComponent::Score>("Score")
		.Property<&FTestPlayerComponent::bReady>("Ready")
		.Property<&FTestPlayerComponent::Home>("Home")
		.Property<&FTestPlayerComponent::Buddy>("Buddy")
		.AssetProperty<&FTestPlayerComponent::BadgeId>("Badge", EAssetType::Texture)
		.Property<&FTestPlayerComponent::Team>("Team")
		.Property<&FTestPlayerComponent::PreferredBody>("PreferredBody", "An engine enum in a game component");
}
