// The person's own calendar and address book: one file each, written after every change.
#pragma once

#include "app.h"

namespace dornix {

// A program with a document that is always there. Other files of the same kind can be opened beside
// it; they are saved as usual.
class PersonalApp : public App {
  public:
    struct About {
        std::string Options::* setting;  // another place for the file
        const char* file;                // its name in the folder with data
        const char* title;
    };
    PersonalApp(Office& office, const About& about);

    void begin() override;                       // show the personal document
    std::shared_ptr<const FileDoc> own() const;  // null: not read yet

    static path own_file(const Office& office, const About& about);

  protected:
    void loop() override;
    void dispatch(const Event& event) override;
    void reloaded(FileDoc& old, FileDoc& fresh) override { fresh.title = old.title; }
    Text status_left(int width) const override;
    path folder() const override;

    bool is_own(const FileDoc& doc) const;

  private:
    DocPtr find_own() const;
    void keep();
    void choose_place();

    const About about_;
};

// The personal document for reading, also when its program is not open. Null: there is none, or it is
// protected by a password.
std::shared_ptr<const FileDoc> peek(Office& office, const char* program, const PersonalApp::About& about,
                                    const std::function<std::shared_ptr<FileDoc>()>& make);

}  // namespace dornix
